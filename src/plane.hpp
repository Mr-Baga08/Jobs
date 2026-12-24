// Show a run on a Plane work item, as one comment. Jobs only writes to Plane and never reads a result from it.
#pragma once
#include "checker.hpp"

namespace jobs {

class Plane {
public:
    // Read the NAME=value lines of a settings file. It holds secrets, so it must be private.
    explicit Plane(const fs::path& settings);

    // Write the comment known as `key`, or bring it up to date. Safe to repeat after a lost reply.
    void show(const Text& work_item, const Text& key, const Text& comment);

    // Ask Plane whether the address, workspace and key work. Returns what was found.
    Text test();

private:
    Text call(const Text& method, const Text& path, const Text& body = "");
    Text root_, headers_;
};

// The run in a few lines. Logs and code stay in Jobs.
Text plane_comment(const Run& run, const Text& headline);

// Where the Plane settings of this account are kept.
fs::path plane_settings();

// Save the Plane settings, readable by this account only. An empty key keeps the one saved before.
void save_plane_settings(const Text& address, const Text& workspace, const Text& key);

// The work item that a change is named after, such as PROJ-12 for proj-12-new-header, or "".
Text work_item_of(const Text& change);

// Show the state of each change that is named after a work item on that work item, when Plane is set up and the state
// changed. Problems are written to the activity, because nobody is waiting for them.
void tell_plane(Checker& checker, const Text& project);

}  // namespace jobs
