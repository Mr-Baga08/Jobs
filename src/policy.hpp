// The trusted policy: which checks must pass. It lives outside the code being checked.
#pragma once
#include <optional>

#include "base.hpp"

namespace jobs {

struct Check {
    Text name;
    Texts command;
    long timeout_seconds = 300, memory_mb = 1024, processes = 256, cpu_percent = 100;
    bool allow_skips = false;
    Texts required_tests;
    Texts inputs;  // the files and folders it reads; empty means everything. A pass is reused while they stay the same
};

struct Policy {
    fs::path path;
    std::vector<Check> checks;
    Texts read_only;
    long approvals = 0;              // how many people must approve each change before a result can be exported
    bool test_after_submit = true;   // start testing by itself when somebody submits
    bool land = false;               // move the target branch forward to a tested and approved result
    std::optional<fs::path> trusted_folder;
    Text digest;  // changes when anything here, a trusted file or a read_only folder changes
};

Policy load_policy(const fs::path& path);

}  // namespace jobs
