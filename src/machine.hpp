// Is this computer ready to run Jobs for a team?
#pragma once
#include "sandbox.hpp"

namespace jobs {

struct Finding {
    enum State { GOOD, PROBLEM } state;
    Text subject, found, advice;  // the advice is empty if all is well
    bool is_size = false;
};

std::vector<Finding> inspect_machine(const fs::path& home);
Text host_name();

}  // namespace jobs
