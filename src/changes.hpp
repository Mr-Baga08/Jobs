// A change is one line of work by a person or an agent: every saved version of it, and a private folder to work in.
// Work that is pushed from another computer has no folder here.
//
// The folder holds only files, no `.git`, because Git obeys settings found there and the agent could edit them. The
// saved versions are ordinary commits, and the reference refs/jobs/changes/NAME says which one is current.
#pragma once
#include "checker.hpp"

namespace jobs {

// Who is asking. The administrator is whoever runs Jobs directly on this computer. Others sign in over SSH.
struct Person {
    Text name;
    bool administrator = true;
};

struct Version {
    Text commit, event;
};

class Changes {
public:
    Changes(Checker& checker, const Text& project, const Person& person);

    // Everyone may read every change. Only its owner or the administrator may alter it.

    // Create a change from the target branch, or from existing work. Returns its folder.
    fs::path start(const Text& name, const Text& target, const Text& commit);
    // Record the folder as it is now. Returns the current version, which is unchanged if nothing was edited.
    Text save(const Text& name, const Text& message = "save");
    std::vector<Version> history(const Text& name);  // newest first; undone versions stay listed
    // Go back to the version before the current one, or to any version in the history.
    Text undo(const Text& name, const Text& version);
    // Bring in the latest target branch, or another submitted change. Returns the conflicted paths. Those files are
    // left in the folder with both versions marked, for the agent to resolve.
    Texts update(const Text& name, const Text& other);
    // Offer the current version for combining. Later edits are not included until the next submit.
    Text submit(const Text& name);
    // Take in and submit work pushed from another computer. `before` is the version it replaces, or empty for a new change.
    // Returns false when the pushed change holds nothing of its own any more: it is then dropped.
    bool receive(const Text& name, const Text& before, const Text& commit);
    // Forget a change and delete its folder. Its last version stays in the store under refs/jobs/dropped.
    Text drop(const Text& name);

    Row change(const Text& name);
    fs::path folder(const Text& name) const { return home_ / name; }

private:
    bool may_alter(const Text& name);
    void require_owner(const Text& name);
    void require_ready(const Text& commit, const Text& target);
    void record(const Text& action, const Text& name, const Text& version);
    fs::path index(const Text& name) const { return home_ / ("." + name + ".index"); }
    Text head(const Text& name);
    Text move(const Text& name, const Text& commit, const Text& reason);
    Text go_to(const Text& name, const Text& commit, const Text& reason);
    Text submitted(const Text& name);

    FileLock lock_;  // no other command alters changes while this one does
    Text project_;
    Person person_;
    Store& store_;
    Repository git_;
    fs::path home_;
};

}  // namespace jobs
