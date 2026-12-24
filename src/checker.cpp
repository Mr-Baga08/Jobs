#include "checker.hpp"

#include <algorithm>
#include <chrono>
#include <nlohmann/json.hpp>

#include "verdict.hpp"

namespace jobs {

static fs::path prepared(const fs::path& home) {
    fs::create_directories(home);
    return fs::canonical(home);
}

static Text has_moved(const Text& target) { return target + " has moved"; }

static bool all_passed(const Run& run) {
    return !run.checks.empty() && std::ranges::all_of(run.checks, [](const Receipt& check) { return check.outcome == "pass"; });
}

Checker::Checker(const fs::path& home) : home_(prepared(home)), store_(home_ / "jobs.sqlite") {}

FileLock Checker::lock(const Text& project, bool wait) {
    fs::create_directories(home_ / "locks");
    return FileLock(home_ / "locks" / project, wait);
}

void Checker::register_project(const Text& name, const fs::path& repository, const fs::path& policy) {
    require_simple_name(name);
    require_usable(repository, policy);
    store_.save_project(name, fs::weakly_canonical(repository), fs::weakly_canonical(policy));
}

void Checker::require_usable(const fs::path& repository, const fs::path& policy) {
    const fs::path repository_path = fs::weakly_canonical(repository), policy_path = fs::weakly_canonical(policy);
    run_git(repository_path, {"rev-parse", "--git-dir"});
    if (!policy_path.lexically_relative(repository_path).string().starts_with(".."))
        throw Error("keep the policy outside the repository it checks");
    load_policy(policy_path);
}

Run Checker::check(const Text& project, const Text& commit, const Text& target, bool rerun) {
    FileLock held = lock(project);
    Repository git = repository(project);
    Text base = git.import_branch(target);
    return verify(git, project, target, base, git.import_commit(commit), rerun);
}

Run Checker::check_folder(const Text& project, const fs::path& folder, const Text& target, bool rerun) {
    Text top = run_git(folder, {"rev-parse", "--show-toplevel"}).out;
    top.pop_back();  // only the line feed: a folder name may end in a blank
    FileLock held = lock(project);
    TemporaryFolder temporary;
    const fs::path index = temporary.path / "index";
    Repository git = repository(project);
    Text base = git.import_branch(target), head = git.import_folder(top, index);
    Run run = verify(git, project, target, base, head, rerun);
    if (git.import_folder(top, index) != head)
        throw Error(top + " changed during the check, so run " + run.id + " does not describe it");
    return run;
}

Run Checker::verify(Repository& git, const Text& project_name, const Text& target, const Text& base, const Text& head, bool rerun) {
    close_interrupted_runs(project_name);
    Policy policy = load_policy(project(project_name)["policy"]);
    Inputs inputs{project_name, target, base, head, policy.digest, runner_digest()};
    if (auto existing = store_.latest_attempt(inputs); existing && !rerun) return describe((*existing)["id"]);

    Texts names;
    for (const Check& check : policy.checks) names.push_back(check.name);
    Text run = store_.start_run(inputs, names), state, reason;
    try {
        state = execute(git, run, project_name, base, head, policy);
    } catch (const Error& error) {
        state = "blocked", reason = error.what();
    }
    store_.finish_run(run, state, reason);
    const Run done = describe(run);
    if (done.verified) git.keep_run(run, git.pinned_commit(done.tree, {base}, "Run " + run + ", as Jobs tested it"));
    return done;
}

Text Checker::execute(Repository& git, const Text& run, const Text& project, const Text& base, const Text& head, const Policy& policy) {
    if (policy.checks.empty()) throw Error("the policy has no checks");
    Merge merge = git.merge(base, head);
    store_.record_merge(run, merge.tree, merge.conflicts);
    if (!merge.conflicts.empty()) return "conflict";
    bool prepared = false;
    for (const Check& check : policy.checks) {
        const Text digest = inputs_digest(git, merge.tree, check, policy);
        if (reuse(run, project, check, digest)) continue;
        if (!prepared) prepare_candidate(git, project, merge.tree), prepared = true;
        run_check(run, project, check, policy);
        if (!digest.empty()) store_.remember_inputs(run, check.name, digest);
    }
    return "finished";
}

// What a check with listed inputs reads: the policy, the runner and the Git object of each input. Empty when it reads everything.
Text Checker::inputs_digest(Repository& git, const Text& tree, const Check& check, const Policy& policy) {
    if (check.inputs.empty()) return "";
    Text identity = policy.digest + '\0' + runner_digest() + '\0' + check.name + '\0';
    for (const Text& input : check.inputs) {
        auto entry = git.objects.find(tree, input);
        identity += input + '\0' + (entry ? entry->mode + " " + entry->id : "none") + '\0';
    }
    return sha256(identity);
}

// A check whose inputs are the same as in an earlier pass passes again, without running.
bool Checker::reuse(const Text& run, const Text& project, const Check& check, const Text& digest) {
    if (digest.empty()) return false;
    auto earlier = store_.passed_with(project, check.name, digest);
    if (!earlier) return false;
    store_.add_receipt(run, {check.name, "pass", "reused from run " + (*earlier)["run_id"] + ", which read the same inputs", 0, (*earlier)["log"]});
    store_.remember_inputs(run, check.name, digest);
    return true;
}

// The folder stays between runs, so that only files that differ are written again.
void Checker::prepare_candidate(Repository& git, const Text& project, const Text& tree) {
    const fs::path work = this->work(project), index = work / "index", unfinished = work / "index.unfinished";
    if (!fs::exists(index)) fs::remove_all(work);  // a first run, or an earlier one was cut off halfway
    fs::create_directories(work);
    if (fs::exists(index)) fs::rename(index, unfinished);
    git.check_out(tree, work / "candidate", unfinished);
    fs::rename(unfinished, index);
}

void Checker::run_check(const Text& run, const Text& project, const Check& check, const Policy& policy) {
    const fs::path log = home_ / "logs" / run / (check.name + ".log"), report = work(project) / "report.xml";
    fs::create_directories(log.parent_path());
    write_file(log, "");
    write_file(report, "");
    auto started = std::chrono::steady_clock::now();
    Execution execution = run_sandboxed(check, policy, unit(run), work(project) / "candidate", report, log);
    double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    Verdict verdict = judge(check, execution, read_file(report));
    if (load_policy(policy.path).digest != policy.digest)
        verdict = {"inconclusive", "the policy changed while the check was running"};
    store_.add_receipt(run, {check.name, verdict.outcome, verdict.reason, std::round(seconds * 100) / 100, log.string()});
}

Text Checker::publish(const Text& number, const Text& branch, bool same_ok) {
    Run run = describe(number);
    Text commit = tested_commit(run);
    repository(run.project).publish(commit, branch, same_ok);
    return commit;
}

Text Checker::tested_commit(const Run& run) {
    if (!run.verified) throw Error("run " + run.id + " is not verified");
    Repository git = repository(run.project);
    if (git.objects.tree_of(run.head) == run.tree) return run.head;
    return git.pinned_commit(run.tree, {run.base, run.head}, "Combine into " + run.target);
}

std::optional<Run> Checker::tested(const Text& project_name, const Text& target, const Text& tree) {
    for (Row& row : store_.runs(project_name)) {
        if (row["target"] != target || row["tree"] != tree) continue;
        Run run = describe(row["id"]);
        bool holds = std::ranges::all_of(run.stale, [&](const Text& why) { return why == has_moved(target); });
        if (run.state == "finished" && holds && !run.superseded && all_passed(run)) return run;
    }
    return std::nullopt;
}

Run Checker::describe(const Text& number) {
    auto found = store_.run(number);
    if (!found) throw Error("there is no run " + number);
    if ((*found)["state"] == "running")
        if (FileLock idle = lock((*found)["project"], false); idle.held()) {
            close_interrupted_runs((*found)["project"]);
            found = store_.run(number);
        }
    Row& row = *found;
    Run run{row["id"], row["started"], row["project"], row["target"], row["base"], row["head"], row["tree"], row["state"], row["reason"]};
    run.conflicts = nlohmann::json::parse(row["conflicts"]).get<Texts>();
    if (run.state == "running" || run.state == "finished") {
        std::map<Text, Receipt> recorded;
        for (Row& receipt : store_.receipts(number))
            recorded[receipt["name"]] = {receipt["name"], receipt["outcome"], receipt["reason"], std::stod(receipt["seconds"]), receipt["log"]};
        for (const Text& name : nlohmann::json::parse(row["required"]).get<Texts>())
            run.checks.push_back(recorded.contains(name) ? recorded[name] : Receipt{name, "inconclusive", "no result recorded", 0, ""});
    }
    run.stale = stale_reasons(row);
    auto latest = store_.latest_attempt({run.project, run.target, run.base, run.head, row["policy_digest"], row["runner_digest"]});
    run.superseded = (*latest)["id"] != number;
    run.verified = run.state == "finished" && run.stale.empty() && !run.superseded && all_passed(run);
    return run;
}

Texts Checker::stale_reasons(const Row& run) {
    Texts reasons;
    try {
        if (repository(run.at("project")).import_branch(run.at("target")) != run.at("base"))
            reasons.push_back(has_moved(run.at("target")));
        if (load_policy(project(run.at("project"))["policy"]).digest != run.at("policy_digest"))
            reasons.push_back("the policy or trusted files changed");
    } catch (const Error& error) {
        reasons.push_back(Text("current inputs cannot be read: ") + error.what());
    }
    if (runner_digest() != run.at("runner_digest")) reasons.push_back("the runner or system packages changed");
    return reasons;
}

std::vector<Run> Checker::runs(const Text& project_name) {
    project(project_name);
    std::vector<Run> found;
    for (Row& run : store_.runs(project_name)) found.push_back(describe(run["id"]));
    return found;
}

Row Checker::project(const Text& name) {
    auto found = store_.project(name);
    if (!found) throw Error("project '" + name + "' is not registered");
    return *found;
}

Repository Checker::repository(const Text& project_name) {
    return {home_ / "repos" / (project_name + ".git"), project(project_name)["repo"]};
}

// Call only while holding the lock: a run still marked running then has lost its process.
void Checker::close_interrupted_runs(const Text& project) {
    for (Row& run : store_.unfinished_runs(project)) {
        stop_sandbox(unit(run["id"]));
        store_.finish_run(run["id"], "finished", "interrupted before it completed");
    }
}

Text Checker::unit(const Text& run) const { return "jobs-" + sha256(home_.string()).substr(0, 8) + "-" + run; }

}  // namespace jobs
