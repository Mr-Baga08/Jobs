// Test exactly one combined version and keep the result. Also works out what a stored result means now.
#pragma once
#include "policy.hpp"
#include "repository.hpp"
#include "store.hpp"

namespace jobs {

struct Run {
    Text id, started, project, target, base, head, tree, state, reason;
    Texts conflicts;
    std::vector<Receipt> checks;
    Texts stale;  // why the result no longer describes the current project
    bool superseded = false, verified = false;
};

class Checker {
public:
    explicit Checker(const fs::path& home);

    void register_project(const Text& name, const fs::path& repository, const fs::path& policy);

    static void require_usable(const fs::path& repository, const fs::path& policy);

    // Check one commit from the developer's repository against a branch.
    Run check(const Text& project, const Text& commit, const Text& target, bool rerun);
    // Check a checkout of the project as it is now, so nobody has to commit first.
    Run check_folder(const Text& project, const fs::path& folder, const Text& target, bool rerun);
    // Check `head` combined with `base`. Both must be in the store and the lock must be held.
    Run verify(Repository& git, const Text& project, const Text& target, const Text& base, const Text& head, bool rerun = false);

    // What a stored run means now. Stale and verified are worked out here and never stored.
    Run describe(const Text& run);
    std::vector<Run> runs(const Text& project);
    // The commit that holds exactly what a verified run tested, ready to be fetched from the store.
    Text tested_commit(const Run& run);
    // A run that passed on exactly these files for the target and still holds, even if the target has since moved to them.
    std::optional<Run> tested(const Text& project, const Text& target, const Text& tree);
    // Publish exactly what a verified run tested, as a new branch in the developer's repository. See Repository::publish.
    Text publish(const Text& run, const Text& branch, bool same_ok = false);

    Row project(const Text& name);  // throws if there is none
    Repository repository(const Text& project);
    FileLock lock(const Text& project, bool wait = true);  // one check at a time in each project; projects never wait for each other
    Text unit(const Text& run) const;  // a name for the run that is unique on this computer

    const fs::path& home() const { return home_; }
    Store& store() { return store_; }

private:
    Text execute(Repository& git, const Text& run, const Text& project, const Text& base, const Text& head, const Policy& policy);
    Text inputs_digest(Repository& git, const Text& tree, const Check& check, const Policy& policy);
    bool reuse(const Text& run, const Text& project, const Check& check, const Text& digest);
    void prepare_candidate(Repository& git, const Text& project, const Text& tree);
    void run_check(const Text& run, const Text& project, const Check& check, const Policy& policy);
    Texts stale_reasons(const Row& run);
    void close_interrupted_runs(const Text& project);
    fs::path work(const Text& project) const { return home_ / "work" / project; }

    fs::path home_;
    Store store_;
};

}  // namespace jobs
