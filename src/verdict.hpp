// Turn one finished execution into pass, fail or inconclusive. Anything unclear is inconclusive.
#pragma once
#include "sandbox.hpp"

namespace jobs {

struct Verdict {
    Text outcome, reason;
};

// `report` is a JUnit XML report as the check wrote it, so nothing in it can be trusted to make sense.
Verdict judge(const Check& check, const Execution& execution, View report);

}  // namespace jobs
