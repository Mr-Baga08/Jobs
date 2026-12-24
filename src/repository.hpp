// Git operations for one project. All work happens in Jobs' own bare store.
// The developer's repository is only read, except by `publish`, which adds one new branch on request, and by `advance`,
// which moves the target branch forward when the policy says to land.
#pragma once
#include "merge.hpp"

namespace jobs {

inline constexpr View SHARED = "shared";  // the Git namespace that other computers see

struct Author {
    Text name = "Jobs";
    Text date;  // with a fixed date, the same content always gets the same ID
};

class Repository {
public:
    Repository(fs::path store, fs::path developer);

    // Find a commit in the developer's repository and copy it here for good. Returns its full ID.
    Text import_commit(const Text& name);
    Text import_branch(const Text& branch) { return import_commit("refs/heads/" + branch); }
    // Copy a checkout as it is now, including uncommitted files, except those Git ignores.
    Text import_folder(const fs::path& folder, const fs::path& index);
    // Add a new branch to the developer's repository. Existing branches are never touched, except that with
    // `same_ok` an existing branch at this very commit is accepted, so a repeated command can go on after a failure.
    void publish(const Text& commit, const Text& branch, bool same_ok = false);
    // Move a branch of the developer's repository from `from` to `to`. Refused if it has moved away from `from`, or if it is
    // checked out somewhere, because the files there would no longer match.
    void advance(const Text& branch, const Text& from, const Text& to);

    // Bring what other computers see up to date: the developer's branches, every change as changes/NAME, and the
    // combined result of recent verified runs as runs/N, which nobody can push to.
    void share();
    // Offer the combined result of a verified run as runs/N. Only the newest `kept` stay.
    void keep_run(const Text& id, const Text& commit, size_t kept = 30);
    bool has_run(const Text& id);

    Text commit(const Text& tree, const Texts& parents, const Text& message, const Author& author);
    Text pinned_commit(const Text& tree, const Texts& parents, const Text& message, const Text& author = "Jobs");
    void pin(const Text& commit);  // keeps a commit from being garbage collected

    Texts merge_bases(const Text& one, const Text& other);  // refuses unrelated histories
    bool contains(const Text& commit, const Text& ancestor);
    Text common_tree(const Texts& bases);  // what versions with these merge bases all started from
    Merge merge(const Text& one, const Text& other, const Texts& names = {});

    void require_no_submodules(const Text& commit);
    // Make the folder match the commit. `git archive` is unsuitable: a change could hide files from it.
    void check_out(const Text& commit, const fs::path& folder, const fs::path& index);
    Text record_files(const fs::path& folder, const fs::path& index);  // every file that is not ignored, as a tree

    Text output(const Texts& arguments, const std::vector<int>& accepted = {0}, const Texts& environment = {});
    const fs::path& path() const { return path_; }

    Objects objects;

private:
    fs::path path_, developer_;
};

}  // namespace jobs
