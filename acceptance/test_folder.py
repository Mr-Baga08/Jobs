"""Checking a checkout as it is now."""
import os, subprocess, unittest
from pathlib import Path
from support import JOBS_DIR, FAIL_TEST, OK_TEST, Jobs, Repo, project

LAUNCHER = f"{JOBS_DIR}/bin/jobs"


class FolderTests(unittest.TestCase):
    def setUp(self):
        self.repo, self.jobs = Repo(), Jobs()
        self.addCleanup(self.repo.close)
        self.addCleanup(self.jobs.close)
        self.repo.commit({"test_a.py": OK_TEST, ".gitignore": "*.tmp\n"})
        self.policy = project(self.jobs, self.repo)
    def check(self, folder=None):
        return self.jobs._json(["check", "proj", "--folder", folder or self.repo.path])
    def write(self, name, text):
        Path(self.repo.path, name).write_text(text)

    def test_every_relevant_edit_needs_a_fresh_result(self):
        before = self.repo.git("status", "--porcelain")
        _, clean, _ = self.check()
        self.assertTrue(clean["verified"])
        self.assertEqual(clean["head"], self.repo.sha("HEAD"))
        self.write("notes.tmp", "ignored")
        self.assertEqual(self.check()[1]["run_id"], clean["run_id"])
        self.write("test_b.py", FAIL_TEST)  # a new file nobody has added to Git
        _, broken, _ = self.check()
        self.assertFalse(broken["verified"])
        Path(self.repo.path, "test_b.py").unlink()
        self.assertEqual(self.check()[1]["run_id"], clean["run_id"])
        self.assertEqual(self.repo.git("status", "--porcelain"), before)

    def test_a_tracked_file_counts_even_if_an_ignore_rule_matches_it(self):
        self.write("kept.tmp", "tracked")
        self.repo.git("add", "--force", "kept.tmp")
        self.repo.git("commit", "-q", "-m", "track it")
        self.assertEqual(self.check()[1]["head"], self.repo.sha("HEAD"))

    def test_another_checkout_is_judged_on_its_own_files(self):
        self.assertTrue(self.check()[1]["verified"])
        other = os.path.join(self.jobs.scratch, "other")
        self.repo.git("worktree", "add", "-q", "--detach", other)
        Path(other, "test_a.py").write_text(FAIL_TEST)
        self.assertFalse(self.check(other)[1]["verified"])
        self.assertTrue(self.check()[1]["verified"])

    def test_an_unrelated_repository_is_refused(self):
        stranger = Repo()
        self.addCleanup(stranger.close)
        stranger.commit({"test_a.py": OK_TEST, "stranger.txt": "x"})
        self.assertEqual(self.check(stranger.path)[0], 2)

    def test_editing_during_the_check_gives_no_result(self):
        self.repo.commit({"test_slow.py": OK_TEST.replace("self.assert", "import time; time.sleep(3); self.assert")})
        running = subprocess.Popen([LAUNCHER, "check", "proj", "--folder", self.repo.path], env=self.jobs.env(),
                                   stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, cwd="/")
        while not list(Path(self.jobs.home).glob("logs/*/unit.log")):
            self.assertIsNone(running.poll())
        self.write("test_a.py", FAIL_TEST)
        _, err = running.communicate(timeout=60)
        self.assertEqual(running.returncode, 2, err)
        self.assertIn("changed during the check", err)


if __name__ == "__main__":
    unittest.main()
