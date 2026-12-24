// Connections to the world outside Jobs, each optional: GitHub (or another Git server) for imports and releases, and Plane
// for showing the state of a change on its work item. The secrets stay on the Jobs server and are never shown again.
#pragma once
#include "checker.hpp"

namespace jobs {

// The address of the review page, ending in a slash, or "" when it is not open.
Text page_root(Checker& checker);

// A GitHub repository as OWNER/REPO or its address, or the address of any other Git server, as Git understands it.
Text git_address(const Text& typed);

// The public half of the project's own key for GitHub, made the first time. Add it to the repository as a deploy key.
Text git_key(Checker& checker, const Text& project);

// Copy a repository from GitHub into Jobs, as the Git folder of a new project. Returns its path.
fs::path import_repository(Checker& checker, const Text& project, const Text& address);

// Send releases of the project to this address from now on.
void connect_repository(Checker& checker, const Text& project, const Text& address);
Text connected_address(Checker& checker, const Text& project);  // or ""

// Ask the connected server whether the project's key opens it. Returns what was found.
Text test_repository(Checker& checker, const Text& project);

}  // namespace jobs
