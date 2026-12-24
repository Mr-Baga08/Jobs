"""Releasing a tested version to another server. A bare repository on this computer stands in for GitHub."""
import shutil, subprocess, tempfile, unittest
from support import Repo
from test_land import Project


class Releases(Project):
    def setUp(self):
        super().setUp()
        self.remote = tempfile.mkdtemp(prefix="qa-remote-")
        self.addCleanup(shutil.rmtree, self.remote, True)
        subprocess.run(["git", "init", "-q", "--bare", self.remote], check=True)
        self.repo.git("remote", "add", "origin", self.remote)
        self.submit("add", {"b.txt": "two\n"})
        self.combine()  # and it lands

    def there(self, *args):
        return subprocess.run(["git", "-C", self.remote, *args], capture_output=True, text=True).stdout.strip()
    def release(self, *args, code=0):
        return self.cmd("release", "proj", *args, code=code)
    def tags(self):
        return self.repo.git("tag", "--list")

    def test_a_tested_main_branch_is_tagged_and_pushed(self):
        self.assertIn("Released main as v1.0", self.release("v1.0"))
        self.assertEqual(self.there("rev-parse", "refs/heads/main"), self.repo.sha("main"))
        self.assertEqual(self.there("rev-parse", "v1.0^{commit}"), self.repo.sha("main"))
        self.assertEqual(self.there("cat-file", "-t", "v1.0"), "tag")
        self.assertIn("release", self.cmd("activity", "proj"))

    def test_an_untested_tip_is_refused(self):
        self.repo.on("main", {"manual.txt": "by hand\n"})
        self.assertIn("has not passed", self.release("v1.0", code=2))
        self.assertEqual((self.tags(), self.there("for-each-ref")), ("", ""))
        self.cmd("check", "proj", self.repo.sha("main"))
        self.release("v1.0")

    def test_a_result_from_an_older_policy_is_refused(self):
        self.policy(approvals=1)
        self.assertIn("has not passed", self.release("v1.0", code=2))

    def test_an_existing_tag_is_refused(self):
        self.release("v1.0")
        self.assertIn("already exists", self.release("v1.0", code=2))

    def test_a_bad_version_name_and_a_missing_remote_leave_nothing_behind(self):
        self.assertIn("cannot be the name", self.release("v 1", code=2))
        self.assertIn("no remote named backup", self.release("v1.0", "--remote", "backup", code=2))
        self.assertEqual(self.tags(), "")

    def test_a_refused_push_is_never_forced_and_can_be_repeated(self):
        other = Repo()
        self.addCleanup(other.close)
        other.commit({"theirs.txt": "theirs\n"})
        other.git("push", "-q", self.remote, "main")
        theirs = self.there("rev-parse", "main")
        self.assertIn("git push failed", self.release("v1.0", code=2))
        self.assertEqual((self.there("rev-parse", "main"), self.there("tag"), self.tags()), (theirs, "", ""))
        self.there("update-ref", "-d", "refs/heads/main")
        self.release("v1.0")

    def test_only_the_administrator_releases(self):
        self.assertIn("only the administrator", self.people.ask("ana", "release proj v1.0")[1])
        self.assertEqual(self.tags(), "")


if __name__ == "__main__":
    unittest.main()
