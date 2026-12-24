#include "github.hpp"

#include "process.hpp"
#include "report.hpp"
#include "review.hpp"

namespace jobs {

static constexpr size_t MOST_NAMES_IN_TITLE = 3;
static const Text RETRY_ADVICE = "\nRunning this command again is safe.";

// Run a program that changes something. A failure says that repeating the command is safe.
static Text must_succeed(const Text& what, const Texts& command) {
    Result result = run(command);
    if (result.exit_code != 0) throw Error(what + " failed: " + trim(result.err) + RETRY_ADVICE);
    return trim(result.out);
}

// Checked before any branch is made, so that a missing remote leaves nothing behind.
static void require_remote(const Text& repository, const Text& remote) {
    if (run({"git", "-C", repository, "remote", "get-url", "--", remote}).exit_code != 0)
        throw Error(repository + " has no remote named " + remote + "; add one, then run this again");
}

// core.hooksPath keeps the developer's own hooks from running; the push never forces, and sends everything or nothing.
static void push(const Text& repository, const Text& remote, const Texts& references) {
    Texts command = {"git", "-C", repository, "-c", "core.hooksPath=/dev/null", "push", "--atomic", remote};
    append(command, references);
    must_succeed("git push", command);
}

static Texts names_of(const std::vector<Row>& included) {
    Texts names;
    for (const Row& change : included) names.push_back(change.at("change"));
    return names;
}

static Text default_title(const Run& run, const Texts& names) {
    if (names.empty()) return "Jobs run " + run.id + " into " + run.target;
    const Text what = names.size() > MOST_NAMES_IN_TITLE ? std::to_string(names.size()) + " changes" : join(names, ", ");
    return "Combine " + what + " into " + run.target;
}

// The headline, then one line for each included change with its owner and approvers, then one line for each check.
static Text pull_request_body(Checker& checker, const Person& person, const Run& run, const std::vector<Row>& included) {
    Review review(checker, run.project, person);
    Text body = headline(run) + "\n\n";
    for (const Row& change : included) {
        const Text name = change.at("change");
        const Texts approvers = review.approved_by(name, change.at("version"));
        const Text owner = (*checker.store().change(run.project, name))["owner"];
        body += "- " + name + ", by " + owner + ", approved by " + (approvers.empty() ? "nobody" : join(approvers, ", ")) + "\n";
    }
    for (const Receipt& check : run.checks) body += "- check " + check.name + ": " + check.outcome + "\n";
    return body;
}

Text open_pull_request(Checker& checker, const Person& person, const Text& number, const Text& branch, const Text& title) {
    Run tested = checker.describe(number);
    require_approvals(checker, tested);
    if (find_program("gh").empty()) throw Error("gh is not installed; install GitHub's gh, sign in with gh auth login, then run this again");
    const Text repository = checker.project(tested.project)["repo"];
    require_remote(repository, "origin");
    checker.publish(number, branch, true);
    push(repository, "origin", {"refs/heads/" + branch});

    const std::vector<Row> included = checker.store().included_in(number);
    const Texts names = names_of(included);
    const Text address = must_succeed("gh pr create", {"env", "-C", repository, "gh", "pr", "create", "--head", branch, "--base", tested.target,
                                                       "--title", title.empty() ? default_title(tested, names) : title, "--body",
                                                       pull_request_body(checker, person, tested, included)});
    const Text url = address.substr(address.rfind('\n') + 1);  // gh prints the address on its last line
    checker.store().record({person.name, tested.project, "pull-request", branch, url});
    return url;
}

static void require_new_tag(const Text& repository, const Text& version) {
    const Text reference = "refs/tags/" + version;
    if (version.starts_with('-') || run({"git", "-C", repository, "check-ref-format", reference}).exit_code != 0)
        throw Error("'" + version + "' cannot be the name of a Git tag");
    if (run({"git", "-C", repository, "rev-parse", "--verify", "--quiet", reference}).exit_code == 0)
        throw Error("the tag " + version + " already exists; give the release a new version");
}

void release(Checker& checker, const Person& person, const Text& project, const Text& version, const Text& target, const Text& remote) {
    const Text repository = checker.project(project)["repo"];
    Repository git = checker.repository(project);
    const Text tip = git.import_branch(target);
    if (!checker.tested(project, target, git.objects.tree_of(tip)))
        throw Error("the tip of " + target + " has not passed the current checks; run jobs check " + project + " " + tip + " --target " + target +
                    " first");
    require_remote(repository, remote);
    require_new_tag(repository, version);
    must_succeed("git tag", {"env", "GIT_COMMITTER_NAME=Jobs", "GIT_COMMITTER_EMAIL=jobs@localhost", "git", "-C", repository, "-c",
                             "core.hooksPath=/dev/null", "tag", "--no-sign", "-a", "-m", "Release " + version, version, tip});
    try {
        push(repository, remote, {"refs/heads/" + target, "refs/tags/" + version});
    } catch (const Error&) {
        run({"git", "-C", repository, "tag", "-d", version});  // so that the same command can be run again
        throw;
    }
    checker.store().record({person.name, project, "release", version, target + " to " + remote});
}

}  // namespace jobs
