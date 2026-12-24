#include "share.hpp"

#include <unistd.h>

#include <algorithm>
#include <format>
#include <iostream>

#include "automatic.hpp"
#include "combiner.hpp"
#include "connect.hpp"
#include "people.hpp"

namespace jobs {

static const Text FETCH = "git-upload-pack", PUSH = "git-receive-pack", NOTHING(40, '0');

bool is_git_request(const Texts& request) { return request.size() == 2 && (request[0] == FETCH || request[0] == PUSH); }

// Git finds its hooks in a folder. Ours holds one line that calls Jobs again.
static fs::path hooks(const fs::path& home) {
    const fs::path folder = home / "hooks", hook = folder / "proc-receive", fresh = folder / ("new-" + std::to_string(getpid()));
    if (fs::exists(hook)) return folder;
    fs::create_directories(folder);
    write_file(fresh, "#!/bin/sh\nexec \"$JOBS_PROGRAM\" receive\n");
    fs::permissions(fresh, fs::perms::owner_all);
    fs::rename(fresh, hook);
    return folder;
}

[[noreturn]] static void become_git(Checker& checker, const Text& person, const Text& project, const Texts& what, const Texts& variables) {
    checker.repository(project).share();
    Texts environment = git_environment();
    append(environment, Texts{"GIT_NAMESPACE=" + Text(SHARED), "JOBS_HOME=" + checker.home().string(), "JOBS_PERSON=" + person,
                              "JOBS_PROJECT=" + project, "JOBS_PROGRAM=" + fs::read_symlink("/proc/self/exe").string()});
    append(environment, variables);
    Texts command = {"git", "-c", "core.hooksPath=" + hooks(checker.home()).string(),
                     "-c", "receive.procReceiveRefs=refs",     // every branch goes through our hook
                     "-c", "receive.fsckObjects=true",         // refuses harmful file names, such as ../x or .git/config
                     "-c", "receive.maxInputSize=1073741824"};  // one push can not fill the disk
    append(command, what);
    replace_process(command, environment);
}

void serve_git(Checker& checker, const Text& person, const Texts& request) {
    Text project = request[1].substr(request[1].starts_with('/') ? 1 : 0);
    if (project.ends_with(".git")) project.resize(project.size() - 4);
    require_project(checker.store(), person, project);
    const Text folder = checker.repository(project).path().string();
    become_git(checker, person, project, {request[0].substr(4), folder}, {});
}

void serve_git_over_web(Checker& checker, const Text& person, const Text& project, const Text& request) {
    if (request != "info/refs" && request != FETCH && request != PUSH) throw Error("there is nothing at this address");
    require_project(checker.store(), person, project);
    const fs::path folder = checker.repository(project).path();
    Texts variables = {"GIT_HTTP_EXPORT_ALL=1", "REMOTE_USER=" + person, "GIT_PROJECT_ROOT=" + folder.parent_path().string(),
                       "PATH_INFO=/" + folder.filename().string() + "/" + request};
    for (const char* name : {"REQUEST_METHOD", "QUERY_STRING", "CONTENT_TYPE", "CONTENT_LENGTH", "HTTP_CONTENT_ENCODING"})
        if (const char* value = getenv(name)) variables.push_back(Text(name) + "=" + value);
    become_git(checker, person, project, {"-c", "http.receivepack=true", "-c", "http.getanyfile=false", "http-backend"}, variables);
}

static Text variable(const char* name) {
    const char* value = getenv(name);
    if (!value) throw Error("`jobs receive` is only for Git to call");
    return value;
}

// Take in one pushed branch. Returns what to tell the person.
static Text receive_branch(Checker& checker, const Text& branch, const Text& before, const Text& after) {
    const View prefix = "refs/heads/changes/";
    if (!branch.starts_with(prefix)) throw Error("push to changes/NAME instead; Jobs never alters other branches");
    const Text name = branch.substr(prefix.size()), project = variable("JOBS_PROJECT");
    Changes changes(checker, project, {variable("JOBS_PERSON"), false});
    if (after == NOTHING) return "Dropped " + name + "; its last version was " + changes.drop(name) + "\n";
    const Text target = before == NOTHING ? "main" : changes.change(name)["target"];
    if (!changes.receive(name, before == NOTHING ? "" : before, after))
        return name + " now matches " + target + ", so nothing of its own is left. It was dropped; its last version is kept.\n";
    Text answer = "Submitted " + name + "\n";
    for (const Text& warning : Combiner(checker, project, target).related(name)) answer += "  warning: " + warning + "\n";
    if (const Text root = page_root(checker); !root.empty()) answer += "Ask a colleague to review it at " + root + "project/" + project + "/change/" + name + "\n";
    return answer + start_testing(checker, project, target) + "\n";
}

// Git's proc-receive protocol: lines that start with their own length as four hex digits. "0000" ends a group.

static std::optional<Text> read_line() {
    char length[5] = {};
    if (!std::cin.read(length, 4)) throw Error("Git stopped in the middle of a push");
    const size_t size = std::stoul(length, nullptr, 16);
    if (size < 4) return std::nullopt;
    Text line(size - 4, '\0');
    std::cin.read(line.data(), std::ssize(line));
    return trim(line);
}

static void write_line(const Text& line) { std::cout << std::format("{:04x}", line.size() + 4) << line; }

void receive(Checker& checker) {
    while (read_line()) {}  // the version and abilities of Git
    write_line("version=1");
    std::cout << "0000" << std::flush;
    std::vector<Texts> pushed;
    while (auto line = read_line()) pushed.push_back(split(*line, ' '));  // before, after, branch
    for (const Texts& it : pushed) {
        try {
            std::cerr << receive_branch(checker, it.at(2), it[0], it[1]);
            write_line("ok " + it[2]);
        } catch (const Error& refusal) {
            Text reason = refusal.what();
            std::ranges::replace(reason, '\n', ' ');
            write_line("ng " + it.at(2) + " " + reason);
        }
    }
    std::cout << "0000" << std::flush;
}

}  // namespace jobs
