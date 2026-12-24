"""Connections on the settings page: GitHub (a bare repository on this computer stands in for it) and Plane (a stand-in server)."""
import os, re, shutil, subprocess, tempfile, threading, unittest
from http.server import HTTPServer
from pathlib import Path
from support import OK_TEST, Jobs, PageServer, Repo, project
from test_plane import StandIn
from test_setup import POLICY


class Connections(PageServer, unittest.TestCase):
    def setUp(self):
        self.repo, self.jobs = Repo(), Jobs()
        self.addCleanup(self.repo.close)
        self.addCleanup(self.jobs.close)
        self.repo.commit({"test_a.py": OK_TEST})
        self.prepare()
        self.start({})
        self.remote = tempfile.mkdtemp(prefix="qa-github-")
        self.addCleanup(shutil.rmtree, self.remote, True)
        subprocess.run(["git", "clone", "-q", "--bare", self.repo.path, self.remote], check=True)

    def press(self, action, **form):
        page = self.get(self.address + action, form)[1]
        return re.search(r'class="notice (done|failed)"[^>]*>(.*?)</p>', page, re.S).groups(), page
    def cli(self, *args):
        return self.jobs.cli(*args, env={"HOME": str(self.home)})
    def there(self, *args):
        return subprocess.run(["git", "-C", self.remote, *args], capture_output=True, text=True).stdout.strip()

    def test_a_project_is_copied_from_github_and_releases_go_back(self):
        (outcome, said), _ = self.press("project", name="shop", repository="file://" + self.remote, policy=POLICY)
        self.assertEqual((outcome, said), ("done", "Saved shop."))
        folder = Path(self.jobs.home, "repositories/shop.git")
        self.assertTrue(Path(folder, "HEAD").exists())
        page = self.get()[1]
        self.assertIn("file://" + self.remote, page)
        self.assertRegex(page, r"Deploy key, with write access: <code>ssh-ed25519 \S+ jobs-shop</code>")
        self.assertEqual(oct(Path(self.jobs.home, "keys/shop").stat().st_mode & 0o777), "0o600")
        self.assertEqual(self.press("github-test", name="shop")[0], ("done", f"Jobs can send releases of shop to file://{self.remote}."))
        self.assertIn("has not passed", self.press("release", name="shop", version="v1.0")[0][1])
        self.cli("check", "shop", "main")
        self.assertEqual(self.press("release", name="shop", version="v1.0")[0][0], "done")
        self.assertEqual(self.there("rev-parse", "v1.0^{commit}"), self.repo.sha("main"))

    def test_a_github_name_becomes_its_address_and_the_key_is_shown(self):
        self.press("project", name="shop", repository=self.repo.path, policy=POLICY)
        (outcome, said), _ = self.press("github", name="shop", address="https://github.com/example/shop")
        self.assertEqual(outcome, "done")
        self.assertIn("Deploy keys", said)
        self.assertRegex(said, r"ssh-ed25519 \S+ jobs-shop")
        self.assertEqual(self.repo.git("remote", "get-url", "origin"), "git@github.com:example/shop.git")
        self.assertIn("IdentitiesOnly=yes", self.repo.git("config", "core.sshCommand"))
        self.assertIn("github.com ssh-ed25519", Path(self.jobs.home, "keys/known_hosts").read_text())
        for wrong in ("example", "-x/y", "a b/c", ""):
            self.assertEqual(self.press("github", name="shop", address=wrong)[0][0], "failed", wrong)

    def test_a_refused_connection_says_what_to_do(self):
        self.press("project", name="shop", repository=self.repo.path, policy=POLICY)
        self.press("github", name="shop", address="/nowhere/at/all")
        (outcome, said), _ = self.press("github-test", name="shop")
        self.assertEqual(outcome, "failed")
        self.assertIn("tick Allow write access", said)


class PlaneConnection(PageServer, unittest.TestCase):
    def setUp(self):
        self.repo, self.jobs = Repo(), Jobs()
        self.addCleanup(self.repo.close)
        self.addCleanup(self.jobs.close)
        self.server_plane = HTTPServer(("127.0.0.1", 0), StandIn)
        self.server_plane.comments, self.server_plane.lose_reply, self.server_plane.redirect, self.server_plane.answers = [], False, None, 0
        threading.Thread(target=self.server_plane.serve_forever, daemon=True).start()
        for cleanup in (self.server_plane.server_close, self.server_plane.shutdown):
            self.addCleanup(cleanup)
        self.url = f"http://127.0.0.1:{self.server_plane.server_port}"
        self.repo.commit({"test_a.py": OK_TEST})
        self.prepare()
        self.start({})

    def press(self, action, **form):
        page = self.get(self.address + action, form)[1]
        return re.search(r'class="notice (done|failed)"[^>]*>(.*?)</p>', page, re.S).groups(), page
    def cli(self, *args):
        return self.jobs.cli(*args, env={"HOME": str(self.home)})
    def ours(self):
        return [entry for entry in self.server_plane.comments if entry.get("external_source") == "jobs"]

    def test_the_key_is_saved_privately_and_never_shown_again(self):
        (outcome, said), page = self.press("plane", address=self.url, workspace="team", key="key")
        self.assertEqual((outcome, said), ("done", "Saved. Jobs can reach Plane and sees 1 projects there."))
        settings = Path(self.home, ".config/jobs/plane.env")
        self.assertEqual(oct(settings.stat().st_mode & 0o777), "0o600")
        self.assertNotIn('value="key"', self.get()[1])
        self.assertIn("saved; type a new one to change it", self.get()[1])
        self.press("plane", address=self.url, workspace="other", key="")
        self.assertIn("PLANE_API_KEY='key'", settings.read_text())
        self.assertIn("https://", self.press("plane", address="http://plane.example.com", workspace="team", key="key")[0][1])
        self.assertIn("other", settings.read_text())  # what was saved before stays

    def test_a_change_named_after_a_work_item_shows_its_state_there(self):
        self.press("plane", address=self.url, workspace="team", key="key")
        project(self.jobs, self.repo, "proj")
        self.assertEqual(self.cli("start", "proj", "shop-12-fix")[0], 0)
        Path(self.jobs.home, "workspaces/proj/shop-12-fix/b.txt").write_text("b\n")
        self.assertEqual(self.cli("submit", "proj", "shop-12-fix")[0], 0)
        self.assertEqual(self.cli("test", "proj", "main")[0], 0)
        self.assertEqual(len(self.ours()), 1)
        self.assertIn("shop-12-fix is included", self.ours()[0]["comment_html"])
        answers = self.server_plane.answers
        self.cli("test", "proj", "main")
        self.assertEqual(self.server_plane.answers, answers)  # nothing new, so Plane is not asked again


if __name__ == "__main__":
    unittest.main()
