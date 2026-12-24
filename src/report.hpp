// Show results to people and programs.
#pragma once
#include "combiner.hpp"

namespace jobs {

Text headline(const Run& run);  // such as "VERIFIED" or "STALE: main has moved"
Text report(const Run& run);
Text report(const Combiner::Combination& combination);
Text as_json(const Run& run);
Text as_json(const Combiner::Combination& combination);
Text submission_as_json(const Text& name, const Text& version, const Texts& warnings);

struct ListedChange {
    Text name, owner, target, submitted;
    fs::path folder;  // empty if the work is done on another computer
    Text outcome, reason;  // of the latest combine that saw the submitted version
    Texts approved_by;
};
Text state_of(const ListedChange& change);  // its outcome, or submitted, or in progress
std::vector<ListedChange> changes_with_outcomes(Checker& checker, const Text& project);  // without their folders
Text report(const std::vector<ListedChange>& changes);
Text as_json(const std::vector<ListedChange>& changes);

Text report(const std::vector<Row>& activity);
Text report_notes(const std::vector<Row>& notes);

}  // namespace jobs
