#include "repository.hpp"

#include <algorithm>
#include <ctime>

namespace jobs {

static Text pin_of(const Text& commit) { return "refs/jobs/pinned/" + commit; }

Repository::Repository(fs::path store, fs::path developer) : objects(store), path_(std::move(store)), developer_(std::move(developer)) {
    if (fs::exists(path_)) return;
    fs::create_directories(path_);
    output({"init", "--quiet", "--bare", "--template="});
    // Every value a change has ever had stays recoverable, which is what makes undo safe.
    output({"config", "core.logAllRefUpdates", "always"});
    output({"config", "gc.reflogExpire", "never"});
    output({"config", "gc.reflogExpireUnreachable", "never"});
}

Text Repository::output(const Texts& arguments, const std::vector<int>& accepted, const Texts& environment) {
    return trim(run_git(path_, arguments, accepted, {}, environment).out);
}

Text Repository::import_commit(const Text& name) {
    Text commit;
    if (!name.starts_with('-'))
        commit = trim(run_git(developer_, {"rev-parse", "--verify", "--quiet", name + "^{commit}"}, {0, 1, 128}).out);
    if (commit.empty()) throw Error("cannot find commit '" + name + "' in " + developer_.string());
    if (fs::exists(path_ / pin_of(commit))) return commit;

    FileLock lock(path_ / "import.lock");
    output({"fetch", "--quiet", "--no-tags", "--no-write-fetch-head", developer_.string(), commit + ":" + pin_of(commit)});
    if (output({"rev-parse", "--verify", "--quiet", pin_of(commit)}, {0, 1}).empty())  // Git skips a shallow history in silence
        throw Error("the history of '" + name + "' is incomplete in " + developer_.string());
    return commit;
}

Text Repository::import_folder(const fs::path& folder, const fs::path& index) {
    Text head = import_commit(trim(run_git(folder, {"rev-parse", "HEAD"}).out));
    output({"read-tree", head}, {0}, {"GIT_INDEX_FILE=" + index.string()});
    Text tree = record_files(folder, index);
    return tree == objects.tree_of(head) ? head : pinned_commit(tree, {head}, "Uncommitted work");
}

void Repository::publish(const Text& commit, const Text& branch, bool same_ok) {
    run_git(developer_, {"check-ref-format", "--branch", branch});
    Text reference = "refs/heads/" + branch;
    Text existing = trim(run_git(developer_, {"rev-parse", "--verify", "--quiet", reference}, {0, 1}).out);
    if (!existing.empty()) {
        if (same_ok && existing == commit) return;
        throw Error("branch '" + branch + "' already exists" + (same_ok ? " at another commit" : ""));
    }
    run_git(developer_, {"fetch", "--quiet", "--no-tags", "--no-write-fetch-head", path_.string(), commit + ":" + reference});
}

void Repository::advance(const Text& branch, const Text& from, const Text& to) {
    const Text reference = "refs/heads/" + branch;
    for (const Text& line : split(run_git(developer_, {"worktree", "list", "--porcelain"}).out, '\n'))
        if (line == "branch " + reference)
            throw Error(branch + " is checked out in " + developer_.string() + "; check out something else there, or register a bare repository");
    run_git(developer_, {"fetch", "--quiet", "--no-tags", "--no-write-fetch-head", path_.string(), to});
    run_git(developer_, {"-c", "core.hooksPath=/dev/null", "update-ref", "-m", "Jobs landed a tested result", reference, to, from});
}

using References = std::map<Text, Text>;  // a commit for each name

void Repository::share() {
    FileLock lock(path_ / "import.lock");
    output({"fetch", "--quiet", "--prune", "--no-tags", "--no-write-fetch-head", developer_.string(),
            "+refs/heads/*:refs/jobs/branches/*", "^refs/heads/changes", "^refs/heads/changes/*"});
    const Text visible = "refs/namespaces/" + Text(SHARED) + "/";
    auto read = [&](const Text& from, const Text& as, References& into) {
        for (const Text& line : split(output({"for-each-ref", "--format=%(objectname) %(refname)", from}), '\n'))
            if (!line.empty()) into[as + line.substr(41 + from.size())] = line.substr(0, 40);
    };
    References wanted, shown;
    read("refs/jobs/branches/", visible + "refs/heads/", wanted);
    read("refs/jobs/changes/", visible + "refs/heads/changes/", wanted);
    read("refs/jobs/runs/", visible + "refs/heads/runs/", wanted);
    read(visible + "refs/heads/", visible + "refs/heads/", shown);
    Text removed, updated;
    for (auto& [name, commit] : shown)
        if (!wanted.contains(name)) removed += "delete " + name + "\n";
    for (auto& [name, commit] : wanted)
        if (!shown.contains(name) || shown[name] != commit) updated += "update " + name + " " + commit + "\n";
    for (const Text& edits : {removed, updated})  // in this order: "a" may have made way for "a/b"
        if (!edits.empty()) run_git(path_, {"update-ref", "--stdin"}, {0}, edits);
    output({"symbolic-ref", visible + "HEAD", visible + "refs/heads/main"});
}

void Repository::keep_run(const Text& id, const Text& commit, size_t kept) {
    require_run_number(id);
    output({"update-ref", "refs/jobs/runs/" + id, commit});
    Texts runs = split(output({"for-each-ref", "--format=%(refname:lstrip=3)", "refs/jobs/runs/"}), '\n');
    std::erase(runs, "");
    std::ranges::sort(runs, [](const Text& a, const Text& b) { return std::stoll(a) > std::stoll(b); });
    for (size_t i = kept; i < runs.size(); ++i) output({"update-ref", "-d", "refs/jobs/runs/" + runs[i]});
}

bool Repository::has_run(const Text& id) {
    return !trim(output({"for-each-ref", "--format=%(refname)", "refs/jobs/runs/" + id})).empty();
}

// Commits

Text Repository::commit(const Text& tree, const Texts& parents, const Text& message, const Author& author) {
    Text date = author.date.empty() ? std::to_string(std::time(nullptr)) + " +0000" : author.date;
    Text content = "tree " + tree + "\n";
    for (const Text& parent : parents) content += "parent " + parent + "\n";
    for (const char* role : {"author", "committer"}) content += Text(role) + " " + author.name + " <jobs@localhost> " + date + "\n";
    return objects.write("commit", content + "\n" + message + "\n");
}

Text Repository::pinned_commit(const Text& tree, const Texts& parents, const Text& message, const Text& author) {
    Text last = objects.read(parents.back());
    size_t committer = last.find("\ncommitter "), date = last.find("> ", committer) + 2;
    Text made = commit(tree, parents, message, {author, last.substr(date, last.find('\n', date) - date)});
    pin(made);
    return made;
}

void Repository::pin(const Text& commit) {
    if (!fs::exists(path_ / pin_of(commit))) output({"update-ref", pin_of(commit), commit});
}

// Combining

Texts Repository::merge_bases(const Text& one, const Text& other) {
    if (one == other || objects.is_parent(one, other)) return {one};  // the usual cases need no search
    Text found = output({"merge-base", "--all", one, other}, {0, 1});
    if (found.empty()) throw Error("the two versions have no history in common");
    return split(found, '\n');
}

bool Repository::contains(const Text& commit, const Text& ancestor) {
    return run_git(path_, {"merge-base", "--is-ancestor", ancestor, commit}, {0, 1}).exit_code == 0;
}

Text Repository::common_tree(const Texts& bases) {
    Text tree = objects.tree_of(bases[0]);
    for (size_t i = 1; i < bases.size(); ++i)  // both sides took over work from each other: start from all of it
        tree = unite_trees(objects, common_tree(merge_bases(bases[0], bases[i])), {tree, objects.tree_of(bases[i])}).tree;
    return tree;
}

Merge Repository::merge(const Text& one, const Text& other, const Texts& names) {
    return unite_trees(objects, common_tree(merge_bases(one, other)), {objects.tree_of(one), objects.tree_of(other)}, names);
}

// Folders

void Repository::require_no_submodules(const Text& commit) {
    Text listing = output({"ls-tree", "-r", commit});
    if (listing.starts_with("160000") || listing.contains("\n160000")) throw Error("Git submodules are not supported");
}

void Repository::check_out(const Text& commit, const fs::path& folder, const fs::path& index) {
    require_no_submodules(commit);
    fs::create_directories(folder);
    output({"--work-tree=" + folder.string(), "read-tree", "--reset", "-u", commit}, {0}, {"GIT_INDEX_FILE=" + index.string()});
}

Text Repository::record_files(const fs::path& folder, const fs::path& index) {
    Texts environment = {"GIT_INDEX_FILE=" + index.string()};
    output({"--work-tree=" + folder.string(), "add", "--all"}, {0}, environment);
    return output({"write-tree"}, {0}, environment);
}

}  // namespace jobs
