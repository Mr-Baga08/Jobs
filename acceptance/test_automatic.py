"""Testing starts by itself after a submit. systemd runs `jobs test` in the background, so these tests poll for results.

Every test waits for its background tests to finish before it removes its folders.
"""
import json, os, re, shutil, subprocess, time, unittest
from pathlib import Path
from support import FAIL_TEST, OK_TEST, Jobs, Repo, project
from test_review import Signed

PROJECT = "auto"


def wait_until(check, seconds=30):
    end = time.time() + seconds
    while time.time() < end:
        if check():
            return True
        time.sleep(0.1)
    return False


class AutomaticTests(unittest.TestCase):
    def setUp(self):
        self.repo, self.jobs = Repo(), Jobs()
        self.addCleanup(self.repo.close)
        self.addCleanup(self.jobs.close)
        self.repo.commit({"test_a.py": OK_TEST, "a.txt": "one\n"})
        self.policy(test_after_submit=True)
        self.people = Signed(self.jobs, self.repo, PROJECT)
        self.addCleanup(self.people.close)
        self.addCleanup(self.wait_for_tests)  # added last, so it runs first

    def policy(self, test_after_submit):
        project(self.jobs, self.repo, PROJECT, settings={"test_after_submit": test_after_submit})
    def admin(self, *args, code=0):
        done = self.jobs.cli(*args)
        self.assertEqual(done[0], code, f"{args}: {done[1]}{done[2]}")
        return done[1] + done[2]
    def start_submit(self, name, files, *how):
        folder = self.admin("start", PROJECT, name).strip()
        for rel, text in files.items():
            Path(folder, rel).write_text(text)
        return self.admin("submit", PROJECT, name, *how)
    def outcomes(self):
        return {change["name"]: change["outcome"] for change in json.loads(self.admin("changes", PROJECT, "--json"))}
    def automatic_runs(self):
        return [line for line in self.admin("activity", PROJECT).splitlines() if re.search(r"automatic\s+combine", line)]
    def wait_for_tests(self):
        def running():
            listed = subprocess.run(["systemctl", "--user", "list-units", "--all", "--plain", "--no-legend", "run-*"],
                                    capture_output=True, text=True).stdout
            return f"jobs test {PROJECT} " in listed
        self.assertTrue(wait_until(lambda: not running()), "a background test is still running")

    def test_a_push_is_combined_by_itself(self):
        self.people.push("ana", "greet", {"greet.py": "x = 1\n"})
        self.assertTrue(wait_until(self.automatic_runs), "no automatic combine after the push")
        self.assertIn(self.outcomes()["greet"], ("included", "failed"))

    def test_a_local_submit_is_combined_by_itself(self):
        self.start_submit("local", {"local.py": "x = 1\n"})
        self.assertTrue(wait_until(self.automatic_runs), "no automatic combine after the submit")
        self.assertIn(self.outcomes()["local"], ("included", "failed"))

    def test_five_quick_submits_each_end_with_an_outcome(self):
        names = [f"quick{i}" for i in range(5)]
        for i, name in enumerate(names):
            self.start_submit(name, {f"q{i}.py": f"q = {i}\n"})
        self.assertTrue(wait_until(lambda: all(self.outcomes().get(name) for name in names)), self.outcomes())
        self.assertTrue(all(self.outcomes()[name] in ("included", "failed") for name in names), self.outcomes())
        self.wait_for_tests()
        self.assertLess(len(self.automatic_runs()), 6)

    def test_a_broken_target_is_reported_to_whoever_waits(self):
        self.repo.commit({"test_b.py": FAIL_TEST})
        self.start_submit("waits", {"w.py": "w = 1\n"})
        self.assertTrue(wait_until(lambda: self.outcomes().get("waits")), "no outcome")
        self.assertIn("main does not pass on its own", self.admin("changes", PROJECT))
        self.assertEqual(self.outcomes()["waits"], "untested")

    def test_nothing_starts_when_testing_after_submit_is_off(self):
        self.policy(test_after_submit=False)
        self.start_submit("quiet", {"quiet.py": "x = 1\n"})
        time.sleep(2)  # nothing to poll for: a test that starts would show up in this time
        self.assertEqual(self.automatic_runs(), [])
        self.assertIsNone(self.outcomes()["quiet"])

    def test_submit_json_stays_valid_with_and_without_testing(self):
        for name, test_after_submit in (("jsonoff", False), ("jsonon", True)):
            self.policy(test_after_submit=test_after_submit)
            self.assertEqual(json.loads(self.start_submit(name, {f"{name}.py": "x = 1\n"}, "--json"))["name"], name)

    def test_the_person_is_told_what_happens(self):
        told = self.start_submit("told", {"told.py": "x = 1\n"})
        self.assertIn("Testing it together with the other changes now", told)
        self.assertIn("changes " + PROJECT, told)
        self.policy(test_after_submit=False)
        silent = self.start_submit("silent", {"silent.py": "x = 1\n"})
        self.assertNotIn("Testing it", silent)

    def test_without_systemd_run_submit_still_succeeds_and_says_so(self):
        tools = Path(self.jobs.scratch, "tools")
        tools.mkdir()
        for folder in os.environ["PATH"].split(":"):
            if not os.path.isdir(folder):
                continue
            for name in os.listdir(folder):
                if name != "systemd-run" and not os.path.lexists(tools / name):
                    os.symlink(os.path.join(folder, name), tools / name)
        self.assertIsNone(shutil.which("systemd-run", path=str(tools)))
        folder = self.admin("start", PROJECT, "lonely").strip()
        Path(folder, "lonely.py").write_text("x = 1\n")
        code, out, err = self.jobs.cli("submit", PROJECT, "lonely", path=str(tools))
        self.assertEqual(code, 0, err)
        self.assertIn("Submitted lonely", out)
        self.assertIn("could not start", out)


if __name__ == "__main__":
    unittest.main()
