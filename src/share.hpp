// Let people on other computers use a project with ordinary Git, over SSH or HTTPS.
//
// They see the project's branches, and every change as a branch named changes/NAME. Git hands every
// pushed branch to `jobs receive`, which takes it in or refuses it.
#pragma once
#include "changes.hpp"

namespace jobs {

bool is_git_request(const Texts& request);
// Become the Git server that was asked for over SSH, such as {"git-upload-pack", "/shop"}. Returns only by throwing.
[[noreturn]] void serve_git(Checker& checker, const Text& person, const Texts& request);
// The same for one web request. `request` is the part of the address after the project, such as "info/refs".
[[noreturn]] void serve_git_over_web(Checker& checker, const Text& person, const Text& project, const Text& request);
// Answer Git, on our input and output, about the branches that somebody pushed.
void receive(Checker& checker);

}  // namespace jobs
