// Run one command on untrusted code: systemd enforces the limits, bubblewrap hides the host.
#pragma once
#include "policy.hpp"

namespace jobs {

struct Execution {
    Text ended;  // systemd's word: success, exit-code, timeout, oom-kill, ... or why nothing started
    int exit_code;
};

Execution run_sandboxed(const Check& check, const Policy& policy, const Text& unit, const fs::path& candidate,
                        const fs::path& report, const fs::path& log);
void stop_sandbox(const Text& unit);

// A file that comes with Jobs, next to the bin folder it runs from.
fs::path supplied_file(const fs::path& name);

// Identifies what can change a result besides the proposal and policy: Jobs itself and system packages.
const Text& runner_digest();

}  // namespace jobs
