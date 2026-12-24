#include "connect.hpp"

#include <algorithm>

#include "process.hpp"

namespace jobs {

// GitHub's own key, as GitHub publishes it, so that nobody can pose as GitHub on the first connection.
static const Text GITHUB_HOST_KEY = "github.com ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIOMqqnkVzrm0SdG6UOoqKLsabgH5C9okWi0dh2l9GKJl\n";

Text page_root(Checker& checker) {
    for (const char* name : {"page-public-address", "page-address"}) {
        const fs::path file = checker.home() / name;
        Text address = fs::exists(file) ? trim(read_file(file)) : "";
        while (address.ends_with('/')) address.pop_back();
        if (!address.empty()) return address + "/";
    }
    return "";
}

Text git_address(const Text& typed) {
    Text address = trim(typed);
    for (const char* prefix : {"https://github.com/", "git@github.com:"})
        if (address.starts_with(prefix)) address = address.substr(Text(prefix).size());
    if (address.ends_with(".git")) address.resize(address.size() - 4);
    const size_t slash = address.find('/');
    auto part = [](View text) { return !text.empty() && text[0] != '.' && text[0] != '-' && std::ranges::all_of(text, [](char c) { return is_word(c) || c == '-' || c == '.'; }); };
    if (slash != Text::npos && part(View(address).substr(0, slash)) && part(View(address).substr(slash + 1)))
        return "git@github.com:" + address + ".git";
    const Text given = trim(typed);
    if (given.starts_with("ssh://") || given.starts_with("https://") || given.starts_with("file://") || given.starts_with("/") || (given.find('@') < given.find(':') && given.find(':') != Text::npos))
        if (!given.starts_with("-") && given.find_first_of(" \t\n") == Text::npos) return given;
    throw Error("'" + given + "' is not a GitHub repository such as example/shop, nor the address of a Git server");
}

static fs::path key_file(Checker& checker, const Text& project) {
    require_simple_name(project);
    return checker.home() / "keys" / project;
}

// The settings that make Git use the project's own key, and nothing else, over SSH.
static Text ssh_command(Checker& checker, const Text& project) {
    const fs::path known = checker.home() / "keys/known_hosts";
    if (!fs::exists(known)) write_file(known, GITHUB_HOST_KEY);
    return "ssh -i '" + key_file(checker, project).string() + "' -o IdentitiesOnly=yes -o IdentityAgent=none -o BatchMode=yes -o UserKnownHostsFile='" +
           known.string() + "' -o StrictHostKeyChecking=accept-new";
}

Text git_key(Checker& checker, const Text& project) {
    const fs::path key = key_file(checker, project);
    if (!fs::exists(key)) {
        fs::create_directories(key.parent_path());
        fs::permissions(key.parent_path(), fs::perms::owner_all);
        Result made = run({"ssh-keygen", "-q", "-t", "ed25519", "-N", "", "-C", "jobs-" + project, "-f", key.string()});
        if (made.exit_code != 0) throw Error("cannot make a key: " + trim(made.err));
    }
    return trim(read_file(key.string() + ".pub"));
}

// What to tell the administrator when GitHub refuses the key.
static Text key_advice(Checker& checker, const Text& project) {
    return "\nIf the repository is private, add this key on GitHub under Settings, Deploy keys, and tick Allow write access:\n" + git_key(checker, project);
}

// Make the repository in `folder` send to `address` with the project's own key.
static void configure(Checker& checker, const Text& project, const fs::path& folder, const Text& address) {
    auto git = [&](const Texts& words) {
        Texts command = {"git", "-C", folder.string()};
        append(command, words);
        Result result = run(command);
        if (result.exit_code != 0) throw Error(trim(result.err));
    };
    git({"config", "core.sshCommand", ssh_command(checker, project)});
    const bool has_origin = run({"git", "-C", folder.string(), "remote", "get-url", "origin"}).exit_code == 0;
    git({"remote", has_origin ? "set-url" : "add", "origin", address});
}

fs::path import_repository(Checker& checker, const Text& project, const Text& address) {
    const Text from = git_address(address);
    const fs::path folder = checker.home() / "repositories" / (project + ".git");
    git_key(checker, project);
    if (fs::exists(folder)) {  // copied before, by an earlier try that went wrong later
        Result had = run({"git", "-C", folder.string(), "remote", "get-url", "origin"});
        if (trim(had.out) == from) return folder;
        throw Error(folder.string() + " already exists");
    }
    Result copied = run({"git", "-c", "core.sshCommand=" + ssh_command(checker, project), "clone", "-q", "--bare", "--", from, folder.string()});
    if (copied.exit_code != 0) throw Error("cannot copy " + from + ": " + trim(copied.err) + key_advice(checker, project));
    configure(checker, project, folder, from);
    return folder;
}

void connect_repository(Checker& checker, const Text& project, const Text& address) {
    const Text to = git_address(address);
    git_key(checker, project);
    configure(checker, project, checker.project(project)["repo"], to);
}

Text connected_address(Checker& checker, const Text& project) {
    Result result = run({"git", "-C", checker.project(project)["repo"], "remote", "get-url", "origin"});
    return result.exit_code == 0 ? trim(result.out) : "";
}

Text test_repository(Checker& checker, const Text& project) {
    const Text address = connected_address(checker, project);
    if (address.empty()) throw Error(project + " is not connected to GitHub yet");
    Result result = run({"git", "-C", checker.project(project)["repo"], "push", "--dry-run", "--porcelain", "origin", "HEAD:refs/heads/jobs-test-only"});
    if (result.exit_code != 0) throw Error("Jobs cannot send releases to " + address + ": " + trim(result.err) + key_advice(checker, project));
    return "Jobs can send releases of " + project + " to " + address + ".";
}

}  // namespace jobs
