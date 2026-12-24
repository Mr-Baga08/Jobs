// Send work to GitHub or another server: a pull request with GitHub's own `gh` program, or a release with plain Git.
// Jobs keeps no GitHub password.
#pragma once
#include "changes.hpp"

namespace jobs {

// Publish the run as `branch`, push only that branch to origin and open a pull request for it. Returns the address.
// Safe to repeat after a failure, as long as the branch stays at the same commit.
Text open_pull_request(Checker& checker, const Person& person, const Text& run, const Text& branch, const Text& title);

// Tag the tip of the target branch as `version`, then push the branch and the tag to the remote. Only a tested tip is released.
void release(Checker& checker, const Person& person, const Text& project, const Text& version, const Text& target, const Text& remote);

}  // namespace jobs
