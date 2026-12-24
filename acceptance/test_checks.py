"""Rules about single checks and folders that need the whole program."""
import os, shutil, sqlite3, subprocess, threading, time, unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from support import OK_TEST, PROGRAM, UNIT, Jobs, Repo, project


class Checks(unittest.TestCase):
    def setUp(self):
        self.repo, self.j = Repo(), Jobs()
        self.addCleanup(lambda: (self.repo.close(), self.j.close()))
        self.repo.commit({"test_base.py": OK_TEST})
        self.policy = project(self.j, self.repo)
    def check(self, files=None, **options):
        if files:
            self.repo.commit(files)
        return self.j.check("proj", "main", **options)[1]
    def test_latest_attempt_wins_even_over_an_earlier_pass(self):
        first = self.check()
        self.assertTrue(first["verified"])
        tools = Path(self.j.scratch, "tools")
        tools.mkdir()
        (tools / "git").symlink_to(shutil.which("git"))
        self.assertFalse(self.check(rerun=True, path=str(tools))["verified"])  # no sandbox on this path
        again = self.j.status(first["run_id"])[1]
        self.assertTrue(again["superseded"] and not again["verified"])
    def test_a_result_is_lost_if_the_policy_changes_during_the_check(self):
        slow = OK_TEST.replace("self.assert", "import time; time.sleep(2); self.assert")
        def edit():
            time.sleep(1)
            Path(self.policy).write_text(Path(self.policy).read_text() + "timeout_seconds = 9\n")
        editor = threading.Thread(target=edit)
        editor.start()
        run = self.check({"test_base.py": slow})
        editor.join()
        self.assertEqual((run["checks"][0]["outcome"], run["checks"][0]["reason"]),
                         ("inconclusive", "the policy changed while the check was running"))
    def test_runner_change_makes_a_result_stale(self):
        run = self.check()
        with sqlite3.connect(Path(self.j.home, "jobs.sqlite")) as database:
            database.execute("UPDATE runs SET runner_digest = 'other'")
        database.close()
        self.assertEqual(self.j.status(run["run_id"])[1]["stale"], ["the runner or system packages changed"])
    def test_submodules_and_shallow_history_are_refused(self):
        shallow = Path(self.j.scratch, "shallow")
        subprocess.run(["git", "clone", "-q", "--depth=1", f"file://{self.repo.path}", str(shallow)], check=True)
        self.j.cli("register", "shallow", str(shallow), "--policy", self.policy)
        code, _, err = self.j.cli("check", "shallow", "main")
        self.assertEqual((code, "incomplete" in err), (2, True), err)
        self.repo.git("-c", "protocol.file.allow=always", "submodule", "add", "-q", self.repo.path, "nested")
        self.repo.git("commit", "-qm", "submodule")
        run = self.check()
        self.assertEqual((run["state"], "submodules" in run["reason"]), ("blocked", True))
        self.repo.git("rm", "-qf", "nested")
        self.assertTrue(self.check({"x": "x"})["verified"])  # the refused run leaves nothing behind
    def test_a_test_expected_to_fail_is_not_a_pass(self):
        expected = OK_TEST.replace("    def", "    @unittest.expectedFailure\n    def").replace("2)", "3)").replace("OkTests", "Odd")
        self.assertEqual(self.check({"test_odd.py": expected})["checks"][0]["outcome"], "inconclusive")
    def test_a_program_can_ask_who_it_is(self):
        self.assertTrue(self.check({"test_base.py": OK_TEST.replace("1 + 1, 2", "__import__('getpass').getuser(), 'worker'")})["verified"])
    def test_files_that_discovery_cannot_reach_prevent_a_pass(self):
        self.assertEqual(self.check({"nested/test_hidden.py": "raise SystemExit\n"})["checks"][0]["outcome"], "inconclusive")
    def test_policy_inside_the_repository_is_refused(self):
        inside = Path(self.repo.path, "policy.toml")
        shutil.copy(self.policy, inside)
        self.assertEqual(self.j.cli("register", "proj", self.repo.path, "--policy", str(inside))[0], 2)
    def test_files_of_an_earlier_check_never_stay_behind(self):
        only = "import os, unittest\n\nclass T(unittest.TestCase):\n    def test_files(self):\n        self.assertEqual(sorted(set(os.listdir()) - {{'__pycache__'}}), {0})\n"
        for extra in ("a", "b"):
            files = sorted(["README.md", "test_base.py", "test_only.py", extra])
            self.repo.git("checkout", "-q", "main")
            self.repo.on(extra, {extra: extra, "test_only.py": only.format(files)})
            _, run, _ = self.j.check("proj", extra)
            self.assertTrue(run["verified"], run)
        # A check that was cut off while writing files leaves a folder without a finished index.
        work = Path(self.j.home, "work", "proj")
        (work / "index").rename(work / "index.unfinished")
        (work / "index.unfinished.lock").touch()
        (work / "candidate/left_behind").touch()
        self.assertTrue(self.j.check("proj", "a", rerun=True)[1]["verified"])

    # Folders

    def start(self):
        code, out, err = self.j.cli("start", "proj", "work")
        self.assertEqual(code, 0, err)
        return Path(out.strip())
    def test_simultaneous_saves_take_turns_and_lose_nothing(self):
        (self.start() / "new.txt").write_text("x")
        with ThreadPoolExecutor() as pool:
            results = list(pool.map(lambda _: self.j.cli("save", "proj", "work"), range(8)))
        self.assertEqual({code for code, _, _ in results}, {0}, results)
        self.assertEqual(len({out for _, out, _ in results}), 1)
    def test_only_real_conflict_markers_stop_a_submit(self):
        guide = self.start() / "guide.rst"
        guide.write_text("Heading\n=======\n")
        self.assertEqual(self.j.cli("submit", "proj", "work")[0], 0)
        guide.write_text(f"<<<<<<< {'a' * 40}\n")
        code, _, err = self.j.cli("submit", "proj", "work")
        self.assertEqual((code, "guide.rst" in err), (2, True))


if __name__ == "__main__":
    unittest.main()
