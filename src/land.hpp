// Move the target branch of the registered repository forward to what was tested, if the policy says `land = true`.
#pragma once
#include <set>

#include "changes.hpp"

namespace jobs {

// Land the result of the newest combine, if it is verified and has its approvals. Otherwise nothing happens.
void land_if_ready(Checker& checker, const Text& project, const Text& target);

// When some changes in the newest combine have their approvals and others do not: the approved ones, which are then
// tested on their own, so that they can land without waiting for the rest.
std::optional<std::set<Text>> approved_part(Checker& checker, const Text& project, const Text& target);

// The same, but a result that went out of date is tested anew first, so that an approval is never left waiting.
void land_after_approval(Checker& checker, const Text& project, const Text& target);

}  // namespace jobs
