#include "report.hpp"

#include "review.hpp"

#include <format>
#include <nlohmann/json.hpp>

namespace jobs {

using Json = nlohmann::ordered_json;

static Text print(const Json& json) {
    return json.dump(2, ' ', true, Json::error_handler_t::replace) + "\n";  // file names in Git need not be valid text
}

static Json or_null(const Text& text) { return text.empty() ? Json() : Json(text); }

Text headline(const Run& run) {
    const Text reason = run.reason.empty() ? "" : ": " + run.reason;
    if (run.verified) return "VERIFIED";
    if (!run.stale.empty()) return "STALE: " + join(run.stale, "; ");
    if (run.superseded) return "SUPERSEDED by a later attempt";
    if (run.state == "finished") return "NOT VERIFIED" + reason;
    Text state = run.state;
    for (char& c : state) c = static_cast<char>(std::toupper(c));
    return state + reason;
}

Text report(const Run& run) {
    Text text = "Run " + run.id + ": " + headline(run) + "\n" +
                "  proposed  " + run.head + "\n" +
                "  target    " + run.base + " (" + run.target + ")\n" +
                "  combined  " + (run.tree.empty() ? "not created" : run.tree) + "\n";
    for (const Text& path : run.conflicts) text += "  conflict  " + path + "\n";
    for (const Receipt& check : run.checks) {
        text += std::format("  {:<13} {} ({}s): {}\n", check.outcome, check.name, check.seconds, check.reason);
        if (!check.log.empty()) text += "                log: " + check.log + "\n";
    }
    return text;
}

Text report(const Combiner::Combination& combination) {
    Text text;
    for (const Outcome& change : combination.changes) {
        text += std::format("{:<9} {}{}\n", change.outcome, change.name, change.reason.empty() ? "" : ": " + change.reason);
        for (const Text& link : change.related) text += "            " + link + "\n";
    }
    return text + (combination.run.empty() ? "Nothing to publish.\n" : "Run " + combination.run + " verified this combination.\n");
}

Text as_json(const Run& run) {
    Json checks = Json::array();
    for (const Receipt& check : run.checks)
        checks.push_back({{"name", check.name}, {"outcome", check.outcome}, {"reason", check.reason},
                          {"seconds", check.seconds}, {"log", check.log}});
    return print({{"run_id", std::stol(run.id)}, {"started", run.started}, {"project", run.project}, {"target", run.target},
                  {"base", run.base}, {"head", run.head}, {"tree", or_null(run.tree)}, {"state", run.state},
                  {"reason", run.reason}, {"conflicts", run.conflicts}, {"checks", checks}, {"stale", run.stale},
                  {"superseded", run.superseded}, {"verified", run.verified}});
}

Text as_json(const Combiner::Combination& combination) {
    Json changes = Json::array();
    for (const Outcome& change : combination.changes)
        changes.push_back({{"name", change.name}, {"outcome", change.outcome}, {"reason", change.reason}, {"related", change.related}});
    return print({{"run_id", combination.run.empty() ? Json() : Json(std::stol(combination.run))}, {"changes", changes}});
}

Text submission_as_json(const Text& name, const Text& version, const Texts& warnings) {
    return print({{"name", name}, {"version", version}, {"warnings", warnings}});
}

std::vector<ListedChange> changes_with_outcomes(Checker& checker, const Text& project) {
    Review review(checker, project, {"", false});
    std::vector<ListedChange> listed;
    for (Row& it : checker.store().changes(project)) {
        ListedChange change{it["name"], it["owner"], it["target"], it["submitted"], {}, {}, {}, {}};
        if (auto latest = checker.store().latest_outcome(project, change.name); latest && (*latest)["version"] == change.submitted) {
            change.outcome = (*latest)["outcome"];
            change.reason = (*latest)["reason"];
        }
        if (!change.submitted.empty()) change.approved_by = review.approved_by(change.name, change.submitted);
        listed.push_back(change);
    }
    return listed;
}

Text state_of(const ListedChange& change) { return !change.outcome.empty() ? change.outcome : change.submitted.empty() ? "in progress" : "submitted"; }

Text report(const std::vector<ListedChange>& changes) {
    Text text;
    for (const ListedChange& change : changes)
        text += std::format("{:<20} {:<12} {:<12} for {}{}{}{}\n", change.name, change.owner,
                            state_of(change), change.target,
                            change.reason.empty() ? "" : "  " + change.reason, change.approved_by.empty() ? "" : "  approved by " + join(change.approved_by, ", "),
                            change.folder.empty() ? "" : "  " + change.folder.string());
    return text;
}

Text as_json(const std::vector<ListedChange>& changes) {
    Json listed = Json::array();
    for (const ListedChange& change : changes)
        listed.push_back({{"name", change.name}, {"owner", change.owner}, {"target", change.target},
                          {"submitted", or_null(change.submitted)}, {"folder", or_null(change.folder.string())},
                          {"outcome", or_null(change.outcome)}, {"reason", change.reason}, {"approved_by", change.approved_by}});
    return print(listed);
}

Text report(const std::vector<Row>& activity) {
    Text text;
    for (const Row& it : activity)
        text += std::format("{} UTC  {:<12} {:<9} {}  {}  {}\n", it.at("at"), it.at("person"), it.at("action"), it.at("project"),
                            it.at("subject"), it.at("detail").substr(0, 12));
    return text;
}

Text report_notes(const std::vector<Row>& notes) {
    Text text;
    for (const Row& it : notes)
        text += std::format("{} UTC  {:<12} {:<9} {}  {}\n", it.at("at"), it.at("person"), it.at("kind"), it.at("version").substr(0, 12),
                            join(split(it.at("text"), '\n'), "\n    "));  // moved in, so a comment can not look like another note
    return text;
}

}  // namespace jobs
