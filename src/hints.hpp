// What a person can do next on the review pages, each with the command that does the same in a terminal. The commands
// are the same on Linux, macOS and Windows (PowerShell with Git for Windows).
#pragma once
#include <map>

#include "report.hpp"

namespace jobs {

// How people reach this Jobs with Git and SSH, such as jobs@build-server.
Text ssh_address(Checker& checker);

// How to get the code of a project and offer a first change.
Text getting_started(Checker& checker, const Text& project);

// What the state of a change asks of its owner or of a reviewer. `action` is the address that its buttons post to.
Text next_step(Checker& checker, const Text& project, const ListedChange& change, bool mine, const Text& action);

// How to fetch exactly what a verified run tested, to build it with a tool that Jobs can not run. Empty if it is gone.
Text build_it(Checker& checker, const Run& run);

// A person's own ways in: an SSH key for Git, and a token for HTTPS.
Text account_box(Checker& checker, const Text& person);
Text change_account(Checker& checker, const Text& person, const Text& what, const std::map<Text, Text>& form);  // what was done

// A patch with a quiet background on the lines it adds and removes. The signs stay, so nothing depends on colour.
Text patch_html(const Text& patch);

// The comment box, and the approve button for anybody but the owner.
Text review_forms(const Text& action, const Text& version, const Text& typed, bool mine);

}  // namespace jobs
