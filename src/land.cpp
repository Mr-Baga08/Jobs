#include "land.hpp"

#include "automatic.hpp"
#include "combiner.hpp"
#include "review.hpp"

namespace jobs {

static const Text NOT_LANDED = "not landed: ";

static bool lands(Checker& checker, const Text& project) { return load_policy(checker.project(project)["policy"]).land; }

// The run of the newest combine, if it may land now.
static std::optional<Run> ready_run(Checker& checker, const Text& project, const Text& target) {
    Store& store = checker.store();
    const Text number = store.latest_combined_run(project, target);
    if (number.empty()) return std::nullopt;
    Run run = checker.describe(number);
    const std::vector<Row> included = store.included_in(number);
    if (!run.verified || included.empty()) return std::nullopt;
    for (Row change : included) {  // nothing lands that was dropped or submitted again since it was tested
        auto now = store.change(project, change["change"]);
        if (!now || (*now)["submitted"] != change["version"]) return std::nullopt;
    }
    try {
        require_approvals(checker, run);
    } catch (const Error&) {
        return std::nullopt;  // it waits for approvals
    }
    return run;
}

// Say in the outcome of each change in the run why it did not land, or take that remark away again.
static void remark(Checker& checker, const Run& run, const Text& why) {
    for (Row change : checker.store().included_in(run.id)) {
        const Text before = (*checker.store().latest_outcome(run.project, change["change"]))["reason"];
        Text reason = before.substr(0, before.find(NOT_LANDED));
        if (reason.ends_with("; ")) reason.resize(reason.size() - 2);
        if (!why.empty()) reason += (reason.empty() ? "" : "; ") + NOT_LANDED + why;
        if (reason != before)
            checker.store().save_outcome(run.project, change["change"], change["version"], "included", reason, run.id);
    }
}

// Whether a submitted change has not landed yet, so that it must be tested against the new target branch.
static bool others_wait(Checker& checker, const Text& project, const Text& target) {
    for (Row change : checker.store().submitted_changes(project, target)) {
        auto latest = checker.store().latest_outcome(project, change["name"]);
        if (!latest || (*latest)["version"] != change["submitted"] || (*latest)["outcome"] != "landed") return true;
    }
    return false;
}

// One new commit on the target for each landing, holding exactly the tested files, so that the work in progress of a
// change, such as a commit with conflict markers, never becomes part of the target's history.
static Text landing_commit(Checker& checker, const Run& run) {
    Repository git = checker.repository(run.project);
    Text message = "Land run " + run.id + "\n";
    for (Row change : checker.store().included_in(run.id))
        message += "\n- " + change["change"] + " (" + (*checker.store().change(run.project, change["change"]))["owner"] + ")";
    const Text commit = git.commit(run.tree, {run.base}, message, {"Jobs", ""});
    git.pin(commit);
    return commit;
}

// Returns whether the target branch was moved.
static bool land(Checker& checker, const Text& project, const Text& target) {
    FileLock idle = checker.lock(project, false);
    if (!idle.held()) {  // a combine may be halfway through saving its outcomes, so look again after it
        start_testing(checker, project, target);
        return false;
    }
    auto run = ready_run(checker, project, target);
    if (!run) return false;
    try {
        checker.repository(project).advance(target, run->base, landing_commit(checker, *run));
    } catch (const Error& refusal) {
        remark(checker, *run, refusal.what());
        return false;
    }
    for (Row change : checker.store().included_in(run->id))
        checker.store().save_outcome(project, change["change"], change["version"], "landed", "in " + target + " since run " + run->id, run->id);
    checker.store().record({"automatic", project, "land", target, "run " + run->id});
    return true;
}

std::optional<std::set<Text>> approved_part(Checker& checker, const Text& project, const Text& target) {
    const Text number = checker.store().latest_combined_run(project, target);
    if (number.empty() || !lands(checker, project)) return std::nullopt;
    std::set<Text> approved;
    bool missing = false;
    for (Row change : checker.store().included_in(number)) {
        if (has_approvals(checker, project, change["change"], change["version"])) approved.insert(change["change"]);
        else missing = true;
    }
    if (!missing || approved.empty()) return std::nullopt;
    return approved;
}

void land_if_ready(Checker& checker, const Text& project, const Text& target) {
    if (!lands(checker, project)) return;
    if (land(checker, project, target) && others_wait(checker, project, target))
        start_testing(checker, project, target);  // against the new target branch
}

void land_after_approval(Checker& checker, const Text& project, const Text& target) {
    if (!lands(checker, project)) return;
    const Text number = checker.store().latest_combined_run(project, target);
    if (!number.empty() && !checker.describe(number).stale.empty()) return (void)start_testing(checker, project, target);
    land_if_ready(checker, project, target);
    if (approved_part(checker, project, target)) start_testing(checker, project, target);  // the approved ones go first
}

}  // namespace jobs
