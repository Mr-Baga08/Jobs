#include "commands.hpp"

#include <algorithm>
#include <iostream>

#include "automatic.hpp"
#include "github.hpp"
#include "land.hpp"
#include "manage.hpp"
#include "report.hpp"
#include "review.hpp"

namespace jobs {

fs::path home_folder() {
    const char* home = getenv("HOME");
    if (!home) throw Error("HOME is not set");
    return home;
}

static Text short_id(const Text& id) { return id.substr(0, 12); }

Text run_number(const Arguments& arguments) {
    Text number = arguments["RUN"];
    require_run_number(number);
    return number;
}

static Changes changes_of(const Session& session, const Arguments& arguments) {
    return {session.checker, arguments["PROJECT"], session.person};
}

static Exit start(const Session& session, const Arguments& arguments) {
    Changes changes = changes_of(session, arguments);
    const Text folder = changes.start(arguments["CHANGE"], arguments["--target"], arguments["--from"]).string();
    std::cout << (session.person.administrator ? folder : "Push your work to changes/" + arguments["CHANGE"]) << "\n";
    return OK;
}

static Exit save(const Session& session, const Arguments& arguments) {
    std::cout << changes_of(session, arguments).save(arguments["CHANGE"], arguments["-m"]) << "\n";
    return OK;
}

static Exit history(const Session& session, const Arguments& arguments) {
    for (const Version& version : changes_of(session, arguments).history(arguments["CHANGE"]))
        std::cout << short_id(version.commit) << "  " << version.event << "\n";
    return OK;
}

static Exit undo(const Session& session, const Arguments& arguments) {
    Text version = changes_of(session, arguments).undo(arguments["CHANGE"], arguments["--to"]);
    std::cout << arguments["CHANGE"] << " is now at " << short_id(version) << "\n";
    return OK;
}

static Exit update(const Session& session, const Arguments& arguments) {
    Texts conflicts = changes_of(session, arguments).update(arguments["CHANGE"], arguments["--with"]);
    for (const Text& path : conflicts) std::cout << "conflict  " << path << "\n";
    std::cout << (conflicts.empty() ? "Up to date.\n" : "Resolve the conflicts above, then submit.\n");
    return conflicts.empty() ? OK : NOT_VERIFIED;
}

static Exit submit(const Session& session, const Arguments& arguments) {
    const Text name = arguments["CHANGE"];
    Changes changes = changes_of(session, arguments);
    Text version = changes.submit(name);
    Texts warnings = Combiner(session.checker, arguments["PROJECT"], changes.change(name)["target"]).related(name);
    const Text testing = start_testing(session.checker, arguments["PROJECT"], changes.change(name)["target"]);
    if (arguments.has("--json")) {
        std::cout << submission_as_json(name, version, warnings);
        return OK;
    }
    std::cout << "Submitted " << name << " at " << short_id(version) << "\n";
    for (const Text& warning : warnings) std::cout << "  warning: " << warning << "\n";
    if (!testing.empty()) std::cout << testing << "\n";
    return OK;
}

static Exit drop(const Session& session, const Arguments& arguments) {
    Text version = changes_of(session, arguments).drop(arguments["CHANGE"]);
    std::cout << "Dropped " << arguments["CHANGE"] << "; its last version was " << version << "\n";
    return OK;
}

static Exit show_difference(const Session& session, const Arguments& arguments) {
    Review review(session.checker, arguments["PROJECT"], session.person);
    const Text version = review.version(arguments["CHANGE"]);  // read first, so a push in between can not be approved unseen
    std::cout << "Version " << version << "\n\n" << review.difference(arguments["CHANGE"]);
    return OK;
}

static Exit comment(const Session& session, const Arguments& arguments) {
    Review(session.checker, arguments["PROJECT"], session.person).comment(arguments["CHANGE"], arguments["TEXT..."]);
    return OK;
}

static Exit list_notes(const Session& session, const Arguments& arguments) {
    std::cout << report_notes(Review(session.checker, arguments["PROJECT"], session.person).notes(arguments["CHANGE"]));
    return OK;
}

static Exit approve(const Session& session, const Arguments& arguments) {
    Review(session.checker, arguments["PROJECT"], session.person).approve(arguments["CHANGE"], arguments["VERSION"]);
    std::cout << "You approved " << arguments["CHANGE"] << " at " << short_id(arguments["VERSION"]) << "\n";
    return OK;
}

static Exit list_changes(const Session& session, const Arguments& arguments) {
    Changes changes = changes_of(session, arguments);
    std::vector<ListedChange> listed = changes_with_outcomes(session.checker, arguments["PROJECT"]);
    for (ListedChange& change : listed)
        if (fs::path folder = changes.folder(change.name); fs::exists(folder)) change.folder = folder;
    if (arguments.has("--json")) std::cout << as_json(listed);
    else std::cout << report(listed);
    return OK;
}

static Exit combine(const Session& session, const Arguments& arguments) {
    auto combination = Combiner(session.checker, arguments["PROJECT"], arguments["--target"]).combine();
    session.checker.store().record({session.person.name, arguments["PROJECT"], "combine", "run " + combination.run, ""});
    land_if_ready(session.checker, arguments["PROJECT"], arguments["--target"]);
    std::cout << (arguments.has("--json") ? as_json(combination) : report(combination));
    return combination.run.empty() ? NOT_VERIFIED : OK;
}

static Exit publish(const Session& session, const Arguments& arguments) {
    require_approvals(session.checker, session.checker.describe(run_number(arguments)));
    Text commit = session.checker.publish(run_number(arguments), arguments["BRANCH"]);
    session.checker.store().record({session.person.name, session.checker.describe(arguments["RUN"]).project, "export", arguments["BRANCH"], commit});
    std::cout << "Created branch " << arguments["BRANCH"] << " at " << commit << "\n";
    return OK;
}

static Exit pull_request(const Session& session, const Arguments& arguments) {
    std::cout << open_pull_request(session.checker, session.person, run_number(arguments), arguments["BRANCH"], arguments["--title"]) << "\n";
    return OK;
}

static Exit show(const Run& run, const Arguments& arguments) {
    std::cout << (arguments.has("--json") ? as_json(run) : report(run));
    return run.verified ? OK : NOT_VERIFIED;
}

static Exit check(const Session& session, const Arguments& arguments) {
    if (arguments.has("[COMMIT]") == arguments.has("--folder")) throw UsageError("give either a commit or --folder");
    if (arguments.has("--folder") && !session.person.administrator) throw UsageError("--folder only works on the computer that runs Jobs");
    const bool rerun = arguments.has("--rerun");
    return show(arguments.has("--folder") ? session.checker.check_folder(arguments["PROJECT"], arguments["--folder"], arguments["--target"], rerun)
                                          : session.checker.check(arguments["PROJECT"], arguments["[COMMIT]"], arguments["--target"], rerun),
                arguments);
}

static Exit status(const Session& session, const Arguments& arguments) { return show(session.checker.describe(run_number(arguments)), arguments); }

static Exit list_runs(const Session& session, const Arguments& arguments) {
    for (const Run& run : session.checker.runs(arguments["PROJECT"]))
        std::cout << run.id << "  " << run.started << " UTC  " << short_id(run.head) << " into " << run.target << "  " << headline(run) << "\n";
    return OK;
}

static Exit show_log(const Session& session, const Arguments& arguments) {
    for (const Receipt& check : session.checker.describe(run_number(arguments)).checks)
        if (check.name == arguments["CHECK"] && !check.log.empty()) {
            std::cout << read_file(check.log);
            return OK;
        }
    throw Error("run " + arguments["RUN"] + " has no log for '" + arguments["CHECK"] + "'");
}

static Exit list_activity(const Session& session, const Arguments& arguments) {
    Store& store = session.checker.store();
    const Text project = arguments["[PROJECT]"];
    std::cout << report(session.person.administrator ? store.activity(project) : store.activity_seen_by(session.person.name, project));
    return OK;
}

static constexpr bool REMOTE = true;
static const Option JSON{"--json"}, TARGET{"--target", "BRANCH", "main"};
const std::vector<Command> COMMANDS = {
    {"register", "add a project, or change its repository or policy", {"PROJECT", "REPOSITORY"}, {{"--policy", "FILE", "", true}}, register_project},
    {"unregister", "take a project out of Jobs; nothing is deleted", {"PROJECT"}, {}, unregister_project},
    {"start", "give an agent its own folder", {"PROJECT", "CHANGE"}, {TARGET, {"--from", "COMMIT"}}, start, REMOTE},
    {"save", "record the folder as it is now", {"PROJECT", "CHANGE"}, {{"-m", "MESSAGE", "save"}}, save},
    {"history", "list every recorded version", {"PROJECT", "CHANGE"}, {}, history, REMOTE},
    {"undo", "go back one version, or to any version", {"PROJECT", "CHANGE"}, {{"--to", "VERSION"}}, undo, REMOTE},
    {"update", "bring in the target branch or another change", {"PROJECT", "CHANGE"}, {{"--with", "CHANGE"}}, update, REMOTE},
    {"submit", "offer the current version for combining", {"PROJECT", "CHANGE"}, {JSON}, submit, REMOTE},
    {"drop", "forget a change and delete its folder", {"PROJECT", "CHANGE"}, {}, drop, REMOTE},
    {"changes", "list a project's changes", {"PROJECT"}, {JSON}, list_changes, REMOTE},
    {"diff", "show how a submitted change differs from its target branch", {"PROJECT", "CHANGE"}, {}, show_difference, REMOTE},
    {"comment", "say something about a submitted change", {"PROJECT", "CHANGE", "TEXT..."}, {}, comment, REMOTE},
    {"approve", "approve somebody else's submitted version, after reading it", {"PROJECT", "CHANGE", "VERSION"}, {}, approve, REMOTE},
    {"notes", "list the comments on a change and who approved it", {"PROJECT", "CHANGE"}, {}, list_notes, REMOTE},
    {"combine", "test all submitted changes together", {"PROJECT"}, {TARGET, JSON}, combine, REMOTE},
    {"export", "publish a verified run as a new Git branch", {"RUN", "BRANCH"}, {}, publish},
    {"pull-request", "push a verified run as a branch and open a pull request with gh", {"RUN", "BRANCH"}, {{"--title", "TEXT"}}, pull_request},
    {"release", "tag the tested target branch as a version and push both to another server", {"PROJECT", "VERSION"},
     {TARGET, {"--remote", "NAME", "origin"}}, release_version},
    {"check", "test one commit, or a checkout as it is now, against a branch", {"PROJECT", "[COMMIT]"},
     {{"--folder", "FOLDER"}, TARGET, {"--rerun"}, JSON}, check, REMOTE},
    {"status", "show what a run means now", {"RUN"}, {JSON}, status, REMOTE},
    {"runs", "list a project's runs", {"PROJECT"}, {}, list_runs, REMOTE},
    {"log", "show what one check of a run printed", {"RUN", "CHECK"}, {}, show_log, REMOTE},
    {"activity", "list who did what", {"[PROJECT]"}, {}, list_activity, REMOTE},
    {"setup", "open a page to check this machine and set up people and projects", {},
     {{"--port", "NUMBER", "8737"}, {"--listen", "ADDRESS"}, {"--for", "ADDRESS"}}, setup},
    {"allow", "let a person sign in over SSH with their own key", {"PERSON", "PUBLIC_KEY_FILE"}, {}, allow},
    {"token", "make the token with which a person signs in over HTTPS; replaces an earlier one", {"PERSON"}, {}, make_token},
    {"revoke", "stop a person from signing in", {"PERSON"}, {}, revoke},
    {"people", "list who can sign in, and their projects", {}, {}, list_people},
    {"grant", "let a person use a project", {"PERSON", "PROJECT"}, {}, grant},
    {"withdraw", "stop a person from using a project", {"PERSON", "PROJECT"}, {}, withdraw},
    {"page", "print your own sign-in link for the review page; it works for 12 hours", {}, {}, show_page, REMOTE},
    {"plane", "show a run on a Plane work item", {"RUN", "WORK_ITEM"}, {}, show_in_plane},
    {"backup", "make a backup of everything Jobs needs, in a folder or to standard output (-)", {"DESTINATION"}, {{"--keep", "N", "14"}}, backup},
    {"restore", "put a backup back into an empty Jobs", {"FILE"}, {}, restore},
};

}  // namespace jobs
