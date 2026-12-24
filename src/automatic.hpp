// Test the submitted changes by themselves, soon after somebody submits. There is no service that waits for this:
// systemd starts `jobs test PROJECT TARGET` once, outside the session of whoever submitted.
#pragma once
#include "checker.hpp"

namespace jobs {

// Returns what to tell the person, or "" if the policy does not want it.
Text start_testing(Checker& checker, const Text& project, const Text& target);

// Combine the submitted changes, unless another process is already about to do so.
void test_now(Checker& checker, const Text& project, const Text& target);

}  // namespace jobs
