// Projects, runs and receipts in one SQLite file. A receipt is written once and never changed.
#pragma once
#include <map>
#include <optional>

#include "base.hpp"

struct sqlite3;

namespace jobs {

using Row = std::map<Text, Text>;  // by column; a missing value is an empty text

struct Receipt {
    Text name, outcome, reason;
    double seconds;
    Text log;
};

// Who did what. The store adds the time.
struct Activity {
    Text person, project, action, subject, detail;
};

// Everything that decides a result. The same inputs always mean the same run.
struct Inputs {
    Text project, target, base, head, policy_digest, runner_digest;
};

class Store {
public:
    explicit Store(const fs::path& path);
    ~Store();
    Store(const Store&) = delete;

    void save_project(const Text& name, const fs::path& repository, const fs::path& policy);
    void hide_project(const Text& name);  // nothing is deleted; saving it again brings it back
    std::optional<Row> project(const Text& name);
    std::vector<Row> projects();

    // Only a digest of each token is kept, so nobody can read the tokens back.
    void save_token(const Text& person, const Text& digest);  // replaces an earlier one
    bool remove_token(const Text& person);
    Text token(const Text& person);  // its digest, or empty
    Texts people_with_tokens();
    Texts people_with_emails();
    Texts names_ever_used();  // by anybody who owned a change or did something, even if they can no longer sign in
    Text person_with_email(const Text& email);  // or ""
    void add_email(const Text& email, const Text& person);

    // Which projects each person may use, and the sign-in links for the review page. Only a digest of each link is kept.
    void grant(const Text& person, const Text& project);
    bool withdraw(const Text& person, const Text& project);  // false if there was nothing to withdraw
    bool has_access(const Text& person, const Text& project);
    Texts projects_of(const Text& person);
    std::vector<Row> activity_seen_by(const Text& person, const Text& project);  // only of their projects
    void forget_person(const Text& person);                                      // their access and their links
    void save_link(const Text& digest, const Text& person);                      // works for 12 hours
    Text link_person(const Text& digest);                                        // or empty

    void add_change(const Text& project, const Text& name, const Text& target, const Text& owner);
    void submit_change(const Text& project, const Text& name, const Text& commit);
    void remove_change(const Text& project, const Text& name);
    std::optional<Row> change(const Text& project, const Text& name);
    std::vector<Row> changes(const Text& project);
    std::vector<Row> submitted_changes(const Text& project, const Text& target);  // in order of first submission

    // What each combine said about each change: included, conflict, failed or held, or untested if it could not say. The latest one counts. Kept when a change is dropped, because
    // its work is still in the runs that included it and still needs approval there.
    void save_outcome(const Text& project, const Text& change, const Text& version, const Text& outcome, const Text& reason, const Text& run);
    std::optional<Row> latest_outcome(const Text& project, const Text& change);  // version, outcome, reason and run
    std::vector<Row> included_in(const Text& run);                               // the name and version of each change
    Text latest_combined_run(const Text& project, const Text& target);           // empty if the last combine passed nothing

    // Comments and approvals, each about one version. They go away with the change.
    void add_note(const Text& project, const Text& change, const Text& version, const Text& person, const Text& kind, const Text& text);
    std::vector<Row> notes(const Text& project, const Text& change);  // at, version, person, kind and text; oldest first

    void record(const Activity& activity);
    std::vector<Row> activity(const Text& project);  // oldest first; of everything if no project is given

    Text start_run(const Inputs& inputs, const Texts& required);  // returns the run's number
    void record_merge(const Text& run, const Text& tree, const Texts& conflicts);
    void finish_run(const Text& run, const Text& state, const Text& reason);
    void add_receipt(const Text& run, const Receipt& receipt);
    std::optional<Row> run(const Text& number);
    std::vector<Row> runs(const Text& project);
    std::vector<Row> unfinished_runs(const Text& project);
    void remember_inputs(const Text& run, const Text& check, const Text& digest);
    std::optional<Row> passed_with(const Text& project, const Text& check, const Text& digest);  // the latest pass that read the same
    std::optional<Row> latest_attempt(const Inputs& inputs);
    std::vector<Row> receipts(const Text& run);

private:
    std::vector<Row> query(const char* statement, const Texts& values = {});
    std::optional<Row> first(const char* statement, const Texts& values);
    sqlite3* connection_ = nullptr;
};

}  // namespace jobs
