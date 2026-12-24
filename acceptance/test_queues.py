"""Projects do not wait for each other, and a check whose inputs did not change is not run again."""
import subprocess, time, unittest
from support import FAIL_TEST, OK_TEST, PROGRAM, UNIT, Jobs, Repo, project

DOCS = {"name": "docs", "command": ["python3", "/jobs/unittest_junit.py", "docs_*.py"], "inputs": ["docs_test.py", "docs/"]}


class Reuse(unittest.TestCase):
    def setUp(self):
        self.repo, self.j = Repo(), Jobs()
        self.addCleanup(lambda: (self.repo.close(), self.j.close()))
        self.repo.commit({"test_code.py": OK_TEST, "docs_test.py": OK_TEST.replace("OkTests", "Docs"), "docs/a.md": "a"})
        project(self.j, self.repo, checks=[UNIT, DOCS])

    def run_main(self, files):
        self.repo.commit(files)
        run = self.j.check("proj", "main")[1]
        return run, {check["name"]: check for check in run["checks"]}

    def test_a_pass_is_reused_while_its_inputs_stay_the_same(self):
        first, _ = self.run_main({"x": "1"})
        second, checks = self.run_main({"test_code.py": OK_TEST + "\n"})
        self.assertTrue(second["verified"])
        self.assertEqual(checks["docs"]["reason"], f"reused from run {first['run_id']}, which read the same inputs")
        self.assertNotIn("reused", checks["unit"]["reason"])  # a check without inputs reads everything
        _, checks = self.run_main({"docs/a.md": "b"})
        self.assertNotIn("reused", checks["docs"]["reason"])
        _, checks = self.run_main({"docs/new.md": "c"})  # a new file in a listed folder counts too
        self.assertNotIn("reused", checks["docs"]["reason"])
        code, out, _ = self.j.cli("log", str(second["run_id"]), "docs")
        self.assertEqual(code, 0)  # the log of the pass it reused

    def test_a_failure_is_never_reused(self):
        self.run_main({"docs_test.py": FAIL_TEST})
        _, checks = self.run_main({"test_code.py": OK_TEST + "\n"})
        self.assertEqual(checks["docs"]["outcome"], "fail")
        self.assertNotIn("reused", checks["docs"]["reason"])

    def test_a_policy_change_runs_everything_again(self):
        self.run_main({"x": "1"})
        project(self.j, self.repo, checks=[UNIT, DOCS | {"timeout_seconds": 60}])
        _, checks = self.run_main({"x": "2"})
        self.assertNotIn("reused", checks["docs"]["reason"])

    def test_inputs_must_be_inside_the_repository(self):
        for wrong in ["../secret", "/etc", "a/../b", ""]:
            with self.assertRaises(AssertionError, msg=wrong):
                project(self.j, self.repo, name="bad", checks=[DOCS | {"inputs": [wrong]}])


class Queues(unittest.TestCase):
    def test_a_busy_project_does_not_hold_up_another(self):
        repo, other, j = Repo(), Repo(), Jobs()
        self.addCleanup(lambda: (repo.close(), other.close(), j.close()))
        repo.commit({"test_slow.py": OK_TEST.replace("self.assert", "import time; time.sleep(6); self.assert")})
        other.commit({"test_quick.py": OK_TEST})
        project(j, repo, name="slow")
        project(j, other, name="quick")
        slow = subprocess.Popen([PROGRAM, "check", "slow", "main", "--target", "main"], env=j.env(), stdout=subprocess.PIPE, text=True)
        time.sleep(1.5)
        started = time.monotonic()
        quick = j.check("quick", "main")[1]
        self.assertTrue(quick["verified"])
        self.assertIsNone(slow.poll(), "the quick project waited for the slow one")
        self.assertLess(time.monotonic() - started, 5)
        self.assertIn("VERIFIED", slow.communicate(timeout=60)[0])  # and the other project's check did not cut it off


if __name__ == "__main__":
    unittest.main()
