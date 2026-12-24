"""Opening a pull request for a verified run, with a stand-in for GitHub's gh that records what it was asked."""
import json, os, shutil, subprocess, sys, tempfile, unittest
from pathlib import Path
from support import OK_TEST, FAIL_TEST, Jobs, Repo, project

GH_STAND_IN = f"""#!{sys.executable}
import json, os, sys
with open(os.environ["GH_LOG"], "a") as log:
    log.write(json.dumps(sys.argv[1:]) + "\\n")
if os.path.exists(os.environ["GH_FAIL"]):
    os.remove(os.environ["GH_FAIL"])
    print("gh: network trouble", file=sys.stderr)
    sys.exit(1)
print("https://github.example.test/owner/repo/pull/7")
"""


class GitHubTests(unittest.TestCase):
    def setUp(self):
        self.repo, self.j = Repo(), Jobs()
        self.addCleanup(self.repo.close)
        self.addCleanup(self.j.close)
        self.origin_path = self.folder("qa-origin-")
        subprocess.run(["git", "init", "-q", "--bare", self.origin_path], check=True)
        self.repo.git("remote", "add", "origin", self.origin_path)
        self.stubs = self.folder("qa-gh-")
        Path(self.stubs, "gh").write_text(GH_STAND_IN)
        Path(self.stubs, "gh").chmod(0o755)
        self.gh_log, self.gh_fail = Path(self.stubs, "calls.log"), Path(self.stubs, "fail-once")
        self.gh_env = {"GH_LOG": str(self.gh_log), "GH_FAIL": str(self.gh_fail)}
        self.gh_path = self.stubs + os.pathsep + os.environ["PATH"]
        self.repo.commit({"test_base.py": OK_TEST}, "target has its own passing test")
        project(self.j, self.repo)

    def folder(self, prefix):
        path = tempfile.mkdtemp(prefix=prefix)
        self.addCleanup(shutil.rmtree, path, True)
        return path

    def combined(self, *names):
        for name in names:
            out = self.j.cli("start", "proj", name)[1]
            folder = next(part for part in out.split() if os.path.isdir(part))
            Path(folder, f"{name}.txt").write_text(name)
            self.assertEqual(self.j.cli("submit", "proj", name)[0], 0)
        code, out, err = self.j.cli("combine", "proj", "--json")
        self.assertEqual(code, 0, out + err)
        return json.loads(out)["run_id"]

    def pull(self, *args, code=0, path=None):
        got, out, err = self.j.cli("pull-request", *args, path=path or self.gh_path, env=self.gh_env)
        self.assertEqual(got, code, out + err)
        return out + err

    def origin(self, *args):
        return subprocess.run(["git", "-C", self.origin_path, *args], capture_output=True, text=True).stdout.strip()

    def gh_calls(self):
        return [json.loads(line) for line in self.gh_log.read_text().splitlines()] if self.gh_log.exists() else []

    def test_verified_run_is_pushed_and_opened_as_a_pull_request(self):
        run = self.combined("c")
        self.assertIn("https://github.example.test/owner/repo/pull/7", self.pull(str(run), "ready"))
        self.assertEqual(self.origin("rev-parse", "refs/heads/ready^{tree}"), self.j.status(run)[1]["tree"])
        [call] = self.gh_calls()
        self.assertEqual(call[:2], ["pr", "create"])
        self.assertEqual(call[call.index("--head") + 1], "ready")
        self.assertEqual(call[call.index("--base") + 1], "main")
        self.assertEqual(call[call.index("--title") + 1], "Combine c into main")
        body = call[call.index("--body") + 1]
        self.assertIn("VERIFIED", body)
        self.assertIn("- c, by ", body)
        self.assertIn("approved by nobody", body)
        self.assertIn("unit: pass", body)
        self.assertIn("pull-request", self.j.cli("activity", "proj")[1])

    def test_missing_approvals_are_refused_before_anything_is_pushed(self):
        project(self.j, self.repo, settings={"approvals": 1})
        run = self.combined("c")
        self.assertIn("has 0 of the 1 approvals it needs", self.pull(str(run), "ready", code=2))
        self.assertEqual(self.origin("rev-parse", "--verify", "-q", "refs/heads/ready"), "")
        self.assertEqual(self.repo.git("for-each-ref", "refs/heads/ready"), "")
        self.assertEqual(self.gh_calls(), [])

    def test_missing_gh_is_said_before_a_branch_is_made(self):
        only_git = self.folder("qa-bin-")
        for tool in ("git", "env"):
            os.symlink(shutil.which(tool), Path(only_git, tool))
        run = self.combined("c")
        self.assertIn("gh is not installed", self.pull(str(run), "ready", code=2, path=only_git))
        self.assertEqual(self.repo.git("for-each-ref", "refs/heads/ready"), "")

    def test_missing_origin_is_said_before_a_branch_is_made(self):
        self.repo.git("remote", "remove", "origin")
        run = self.combined("c")
        self.assertIn("no remote named origin", self.pull(str(run), "ready", code=2))
        self.assertEqual(self.repo.git("for-each-ref", "refs/heads/ready"), "")
        self.assertEqual(self.gh_calls(), [])

    def test_a_failed_gh_is_repeated_safely(self):
        run = self.combined("c")
        self.gh_fail.write_text("")
        out = self.pull(str(run), "ready", code=2)
        self.assertIn("network trouble", out)
        self.assertIn("Running this command again is safe", out)
        self.pull(str(run), "ready")
        self.assertEqual(len(self.gh_calls()), 2)
        self.assertEqual(self.origin("rev-parse", "refs/heads/ready"), self.repo.sha("ready"))

    def test_a_branch_at_another_commit_is_refused(self):
        run = self.combined("c")
        self.repo.on("taken", {"t.txt": "t"})
        self.repo.git("checkout", "-q", "main")
        before = self.repo.sha("taken")
        self.assertIn("already exists at another commit", self.pull(str(run), "taken", code=2))
        self.assertEqual(self.repo.sha("taken"), before)
        self.assertEqual(self.gh_calls(), [])

    def test_a_run_that_is_not_verified_is_refused(self):
        self.repo.on("bad", {"test_bad.py": FAIL_TEST})
        self.repo.git("checkout", "-q", "main")
        run = self.j.check("proj", self.repo.sha("bad"))[1]["run_id"]
        self.assertIn("is not verified", self.pull(str(run), "ready", code=2))
        self.assertEqual(self.repo.git("for-each-ref", "refs/heads/ready"), "")
        self.assertEqual(self.gh_calls(), [])

    def test_title_can_be_set_and_the_default_counts_many_changes(self):
        run = self.combined("a", "b", "c", "d")
        self.pull(str(run), "many")
        self.pull(str(run), "named", "--title", "Ship the thing")
        first, second = self.gh_calls()
        self.assertEqual(first[first.index("--title") + 1], "Combine 4 changes into main")
        self.assertEqual(second[second.index("--title") + 1], "Ship the thing")


if __name__ == "__main__":
    unittest.main()
