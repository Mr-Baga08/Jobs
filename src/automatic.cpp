#include "automatic.hpp"

#include "combiner.hpp"
#include "land.hpp"
#include "plane.hpp"
#include "process.hpp"

namespace jobs {

Text start_testing(Checker& checker, const Text& project, const Text& target) {
    if (!load_policy(checker.project(project)["policy"]).test_after_submit) return "";
    if (find_program("systemd-run").empty()) return "The tests could not start by themselves: systemd-run is missing";
    const char* path = getenv("PATH");
    const Result result = run({"systemd-run", "--user", "--quiet", "--collect", "--no-block", "--property=StandardOutput=null",
                               "--setenv=JOBS_HOME=" + checker.home().string(), "--setenv=PATH=" + Text(path ? path : "/usr/bin:/bin"),
                               fs::read_symlink("/proc/self/exe").string(), "test", project, target});
    return result.exit_code == 0 ? "Testing it together with the other changes now. See the result with: changes " + project
                                 : "The tests could not start by themselves: " + trim(result.err);
}

void test_now(Checker& checker, const Text& project, const Text& target) {
    const Text name = sha256(project + '\0' + target).substr(0, 16);
    std::optional<FileLock> next(std::in_place, checker.home() / ("next-" + name), false);
    if (!next->held()) return;  // the process that holds it has not read the submitted changes yet, so it will see ours
    FileLock testing(checker.home() / ("testing-" + name));
    next.reset();
    try {
        const auto combination = Combiner(checker, project, target).combine();
        checker.store().record({"automatic", project, "combine", "run " + combination.run, ""});
    } catch (const Error& problem) {  // nobody is watching, so whoever waits for an outcome must find the problem there
        for (Row& change : checker.store().submitted_changes(project, target))
            checker.store().save_outcome(project, change["name"], change["submitted"], "untested", problem.what(), "");
    }
    land_if_ready(checker, project, target);
    if (auto approved = approved_part(checker, project, target)) {
        Combiner(checker, project, target).combine(approved);
        land_if_ready(checker, project, target);
    }
    tell_plane(checker, project);
}

}  // namespace jobs
