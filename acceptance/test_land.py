"""Landing: with `land = true` the target branch moves forward to a tested and approved result."""
import json, subprocess, unittest
from pathlib import Path
from support import FAIL_TEST, OK_TEST, Jobs, Repo, project
from test_automatic import wait_until
from test_plant import l5x
from test_review import Signed


class Project(unittest.TestCase):
    def setUp(self):
        self.repo, self.j = Repo(), Jobs()
        self.addCleanup(self.repo.close)
        self.addCleanup(self.j.close)
        self.repo.commit({"test_base.py": OK_TEST, "a.txt": "one\n", "cell.L5X": l5x("XIC(A)OTE(B);")})
        self.repo.git("checkout", "-q", "--detach")  # nobody has main checked out, as on a server
        self.start_of_main = self.repo.sha("main")
        self.policy()
        self.people = Signed(self.j, self.repo, "proj")
        self.addCleanup(self.people.close)

    def policy(self, **settings):
        project(self.j, self.repo, settings={"land": True} | settings)
    def cmd(self, *args, code=0):
        got, out, err = self.j.cli(*args)
        self.assertEqual(got, code, f"{args}: {out}{err}")
        return out + err
    def submit(self, name, files):
        if not (folder := Path(self.j.home, "workspaces/proj", name)).exists():
            self.cmd("start", "proj", name)
        for path, text in files.items():
            (folder / path).write_text(text)
        return json.loads(self.cmd("submit", "proj", name, "--json"))["version"]
    def combine(self, code=0):
        return json.loads(self.cmd("combine", "proj", "--json", code=code))
    def approve(self, name, version):
        status, text = self.people.ask("ana", f"approve proj {name} {version}")
        self.assertEqual(status, 200, text)
    def changes(self):
        return {change["name"]: change for change in json.loads(self.cmd("changes", "proj", "--json"))}
    def on_main(self, path):
        return self.repo.git("show", "main:" + path)
    def landed(self):
        return [line for line in self.cmd("activity", "proj").splitlines() if " land " in line]

class Landing(Project):
    def test_a_passing_combine_lands_without_approvals(self):
        self.submit("add", {"b.txt": "two\n"})
        run = self.combine()["run_id"]
        self.assertEqual(self.on_main("b.txt"), "two")
        self.assertEqual(self.repo.sha("main~1"), self.start_of_main)
        self.assertEqual(self.repo.sha("main^{tree}"), self.j.status(run)[1]["tree"])
        self.assertIn(f"run {run}", self.landed()[0])

    def test_a_landed_change_is_listed_and_skipped_as_after_a_manual_merge(self):
        self.submit("add", {"b.txt": "two\n"})
        self.combine()
        self.assertEqual(self.changes()["add"]["outcome"], "landed")
        self.assertEqual(self.combine(code=1)["changes"], [])
        self.assertEqual(self.changes()["add"]["outcome"], "landed")

    def test_main_gets_one_commit_with_the_tested_files_and_not_the_work_in_progress(self):
        self.submit("add", {"b.txt": "two\n"})
        version = self.submit("add", {"b.txt": "three\n"})
        run = self.combine()["run_id"]
        self.assertEqual(self.repo.git("rev-list", "--count", f"{self.start_of_main}..main"), "1")
        self.assertIn(f"Land run {run}", self.repo.git("log", "-1", "--format=%B", "main"))
        self.assertIn("- add (", self.repo.git("log", "-1", "--format=%B", "main"))
        self.assertNotEqual(subprocess.run(["git", "-C", self.repo.path, "merge-base", "--is-ancestor", version, "main"]).returncode, 0)

    def test_land_off_never_moves_the_branch(self):
        self.policy(land=False, approvals=1)
        version = self.submit("add", {"b.txt": "two\n"})
        self.combine()
        self.approve("add", version)
        self.assertEqual(self.repo.sha("main"), self.start_of_main)
        self.assertEqual(self.landed(), [])

    def test_it_waits_for_an_approval_and_lands_right_after_it(self):
        self.policy(approvals=1)
        version = self.submit("add", {"b.txt": "two\n"})
        self.combine()
        self.assertEqual(self.repo.sha("main"), self.start_of_main)
        self.approve("add", version)
        self.assertEqual(self.on_main("b.txt"), "two")

    def test_a_version_submitted_after_the_test_waits_for_its_own_test(self):
        self.policy(approvals=1)
        self.submit("add", {"b.txt": "two\n"})
        self.combine()
        newer = self.submit("add", {"b.txt": "three\n"})
        self.approve("add", newer)
        self.assertEqual(self.repo.sha("main"), self.start_of_main)
        self.combine()
        self.assertEqual(self.on_main("b.txt"), "three")

    def test_a_failed_run_never_lands(self):
        self.submit("bad", {"test_bad.py": FAIL_TEST})
        self.combine(code=1)
        self.assertEqual(self.repo.sha("main"), self.start_of_main)

    def test_a_branch_that_moved_is_never_overwritten(self):
        self.policy(approvals=1)
        version = self.submit("add", {"b.txt": "two\n"})
        self.combine()
        self.repo.on("main", {"manual.txt": "by hand\n"})
        self.repo.git("checkout", "-q", "--detach")
        moved = self.repo.sha("main")
        self.approve("add", version)
        self.assertEqual(self.repo.sha("main"), moved)
        self.assertEqual(self.landed(), [])

    def test_a_checked_out_branch_is_refused_and_the_outcome_says_why(self):
        self.repo.git("checkout", "-q", "main")
        self.submit("add", {"b.txt": "two\n"})
        self.combine()
        self.assertEqual(self.repo.sha("main"), self.start_of_main)
        self.assertEqual(self.repo.git("status", "--porcelain"), "")
        self.assertIn("not landed: main is checked out", self.changes()["add"]["reason"])

    def test_a_bare_repository_lands(self):
        bare = Path(self.j.scratch, "server.git")
        subprocess.run(["git", "clone", "-q", "--bare", self.repo.path, str(bare)], check=True)
        self.cmd("register", "proj", str(bare), "--policy", str(Path(self.j.scratch, "proj.toml")))
        self.submit("add", {"b.txt": "two\n"})
        run = self.combine()["run_id"]
        tree = subprocess.run(["git", "-C", str(bare), "rev-parse", "main^{tree}"], capture_output=True, text=True).stdout.strip()
        self.assertEqual(tree, self.j.status(run)[1]["tree"])

    def test_a_safety_change_never_lands(self):
        self.submit("guard", {"cell.L5X": l5x("XIC(A)OTE(B);", safety="XIC(Window)OTE(Safe);")})
        self.submit("add", {"b.txt": "two\n"})
        outcomes = {change["name"]: change["outcome"] for change in self.combine()["changes"]}
        self.assertEqual(outcomes, {"guard": "held", "add": "included"})
        self.assertEqual(self.on_main("b.txt"), "two")
        self.assertNotIn("Window", self.on_main("cell.L5X"))


class LandingByItself(Project):
    """With testing after a submit on, nobody has to run anything."""
    def setUp(self):
        super().setUp()
        self.addCleanup(self.wait_for_tests)  # added last, so it runs first

    def wait_for_tests(self):
        def running():
            listed = subprocess.run(["systemctl", "--user", "list-units", "--all", "--plain", "--no-legend", "run-*"],
                                    capture_output=True, text=True).stdout
            return "jobs test proj main" in listed
        self.assertTrue(wait_until(lambda: not running()), "a background test is still running")

    def outcome(self, name):
        return self.changes()[name]["outcome"]

    def test_a_submit_is_tested_and_landed(self):
        self.policy(test_after_submit=True)
        self.submit("add", {"b.txt": "two\n"})
        self.assertTrue(wait_until(self.landed), self.changes())
        self.assertEqual(self.on_main("b.txt"), "two")

    def test_the_others_are_tested_again_after_landing(self):
        self.policy(test_after_submit=True, approvals=1)
        first = self.submit("first", {"a.txt": "first\n"})
        self.submit("second", {"a.txt": "second\n"})
        self.assertTrue(wait_until(lambda: self.outcome("second") == "conflict" and self.outcome("first") == "included"), self.changes())
        before = self.cmd("activity", "proj").count(" combine ")
        self.approve("first", first)
        self.assertEqual(self.on_main("a.txt"), "first")
        self.assertTrue(wait_until(lambda: self.cmd("activity", "proj").count(" combine ") > before), "not tested again")
        self.assertEqual(self.outcome("second"), "conflict")

    def test_approved_changes_land_without_waiting_for_the_others(self):
        self.policy(test_after_submit=True, approvals=1)
        first = self.submit("first", {"b.txt": "first\n"})
        second = self.submit("second", {"c.txt": "second\n"})
        self.assertTrue(wait_until(lambda: self.outcome("first") == self.outcome("second") == "included"), self.changes())
        self.approve("first", first)
        self.assertTrue(wait_until(lambda: self.outcome("first") == "landed"), self.changes())
        self.assertEqual(self.on_main("b.txt"), "first")
        self.assertNotIn("c.txt", self.repo.git("ls-tree", "--name-only", "main"))
        landed = self.landed()[-1].split("run ")[1]
        self.assertEqual(self.repo.sha("main^{tree}"), self.j.status(landed)[1]["tree"])  # exactly what was tested
        self.approve("second", second)
        self.assertTrue(wait_until(lambda: self.outcome("second") == "landed"), self.changes())
        self.assertEqual((self.on_main("b.txt"), self.on_main("c.txt")), ("first", "second"))

    def test_a_held_safety_change_stays_held_while_approved_ones_land(self):
        self.policy(test_after_submit=True, approvals=1)
        self.submit("guard", {"cell.L5X": l5x("XIC(A)OTE(B);", safety="XIC(Window)OTE(Safe);")})
        add = self.submit("add", {"b.txt": "two\n"})
        self.assertTrue(wait_until(lambda: self.outcome("add") == "included"), self.changes())
        self.approve("add", add)
        self.assertTrue(wait_until(lambda: self.outcome("add") == "landed"), self.changes())
        self.assertEqual(self.outcome("guard"), "held")
        self.assertNotIn("Window", self.on_main("cell.L5X"))

    def test_an_approval_after_main_moved_tests_again_and_lands(self):
        self.policy(test_after_submit=True, approvals=1)
        version = self.submit("add", {"b.txt": "two\n"})
        self.assertTrue(wait_until(lambda: self.outcome("add") == "included"), self.changes())
        self.repo.on("main", {"manual.txt": "by hand\n"})
        self.repo.git("checkout", "-q", "--detach")
        self.approve("add", version)
        self.assertTrue(wait_until(self.landed), self.changes())
        self.assertEqual((self.on_main("manual.txt"), self.on_main("b.txt")), ("by hand", "two"))


if __name__ == "__main__":
    unittest.main()
