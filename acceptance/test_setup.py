"""The page of `jobs setup`: what it can change, and who it refuses."""
import re, shutil, signal, socket, subprocess, time, unittest, urllib.parse
from pathlib import Path
from support import OK_TEST, PROGRAM, Jobs, PageServer, Repo

POLICY = '[[checks]]\nname = "unit"\ncommand = ["python3", "/jobs/unittest_junit.py", "test_*.py"]\n'


class SetupTests(PageServer, unittest.TestCase):
    def setUp(self):
        self.repo, self.jobs = Repo(), Jobs()
        self.addCleanup(self.repo.close)
        self.addCleanup(self.jobs.close)
        self.prepare()
        self.start({})
    def press(self, action, **form):
        page = self.get(self.address + action, form)[1]
        return re.search(r'class="notice (done|failed)"[^>]*>(.*?)</p>', page, re.S).groups(), page
    def key(self):
        subprocess.run(["ssh-keygen", "-q", "-t", "ed25519", "-N", "", "-f", f"{self.home}/ana"], check=True)
        return Path(self.home, "ana.pub").read_text()

    def test_the_machine_is_really_tried(self):
        code, page = self.get()
        self.assertEqual(code, 200)
        self.assertRegex(page, r"<p>\d+ cores, \d+ GB memory, \d+ GB free</p>")
        self.assertNotIn("Protected test runs", page)  # only shown if they do not work
        self.server.kill()
        for program in ("git", "systemctl"):  # but no bwrap
            Path(self.home, program).symlink_to(shutil.which(program))
        self.start({"PATH": str(self.home)})
        self.assertIn("Protected test runs: Not working", self.get()[1])
        self.assertNotIn("{{", page)

    def test_people(self):
        key = self.key()
        self.assertEqual(self.press("allow", name="ana", key=key + "\r\n")[0][0], "done")
        self.assertIn("serve ana", Path(self.home, ".ssh/authorized_keys").read_text())
        (outcome, _), page = self.press("allow", name='<b>"', key="</textarea><b>x")
        self.assertEqual(outcome, "failed")
        self.assertNotIn("<b>x", page)
        self.assertIn("&lt;/textarea&gt;&lt;b&gt;x", page)  # what was typed is still there
        self.assertEqual(self.press("allow", name="eve", key=f"{key}\nssh-ed25519 AAAA")[0][0], "failed")
        self.assertEqual(self.press("revoke", name="ana")[0][0], "done")
        self.assertEqual(Path(self.home, ".ssh/authorized_keys").read_text(), "")
        self.assertRegex(self.jobs.cli("activity")[1], r"allow .*ana[\s\S]*revoke .*ana")

    def test_tokens(self):
        (outcome, said), page = self.press("allow", name="ana", key="")
        self.assertEqual(outcome, "done")
        token = re.search(r"[0-9a-f]{32}$", said).group()
        self.assertIn("New token for ana", page)
        self.assertNotIn(token, self.get()[1])  # shown only once
        self.assertNotIn(token, self.press("token", name="ana")[0][1])
        self.assertEqual(self.press("revoke", name="ana")[0][0], "done")
        self.assertNotIn("New token for ana", self.get()[1])

    def test_projects(self):
        commit = self.repo.commit({"test_a.py": OK_TEST})
        shop = dict(name="shop", repository=self.repo.path)
        self.assertEqual(self.press("project", **shop, policy=POLICY.replace("\n", "\r\n"))[0][0], "done")
        self.assertTrue(self.jobs.check("shop", commit)[1]["verified"])
        for wrong in (dict(shop, policy="[[checks]]\nnam = 1"), dict(shop, policy=POLICY, repository="/nowhere"),
                      dict(shop, policy=POLICY, repository="shop"), dict(shop, policy=POLICY, name="../x")):
            (outcome, _), page = self.press("project", **wrong)
            self.assertEqual(outcome, "failed", wrong)
            self.assertIn(wrong["repository"], page)
        kept = Path(self.jobs.home, "policies")
        self.assertEqual([file.name for file in kept.iterdir()], ["shop.toml"])
        self.assertEqual(Path(kept, "shop.toml").read_text(), POLICY)

    def test_a_removed_project_can_come_back(self):
        commit = self.repo.commit({"test_a.py": OK_TEST})
        shop = dict(name="shop", repository=self.repo.path, policy=POLICY)
        self.press("project", **shop)
        run = str(self.jobs.check("shop", commit)[1]["run_id"])
        (outcome, _), page = self.press("remove", name="shop")
        self.assertEqual(outcome, "done")
        self.assertNotIn("project/shop", page)
        self.assertEqual(self.press("remove", name="shop")[0][0], "failed")
        for command in (("changes", "shop"), ("start", "shop", "x"), ("export", run, "out"), ("unregister", "shop"), ("check", "shop", commit)):
            code, _, said = self.jobs.cli(*command)
            self.assertEqual((code, "not registered" in said or "not verified" in said), (2, True), (command, said))
        self.press("project", **shop)
        self.assertIn(f"{run}  ", self.jobs.cli("runs", "shop")[1])
        self.assertEqual(self.jobs.cli("unregister", "shop")[0], 0)

    def test_a_policy_that_lives_elsewhere_is_changed_there(self):
        elsewhere = Path(self.jobs.scratch, "mine.toml")
        elsewhere.write_text(POLICY)
        self.jobs.cli("register", "shop", self.repo.path, "--policy", str(elsewhere))
        self.assertIn("test_*.py", self.get()[1])
        self.press("project", name="shop", repository=self.repo.path, policy=POLICY + "timeout_seconds = 9\n")
        self.assertIn("timeout_seconds = 9", elsewhere.read_text())

    def test_others_get_nothing(self):
        root = f"http://127.0.0.1:{self.port}/"
        for address in (root, root + "allow", root + "0" * 32 + "/"):
            self.assertEqual(self.get(address)[0], 404)
            self.assertEqual(self.get(address, {"name": "eve", "key": self.address})[0], 404)
        self.assertEqual(self.get(host="evil.example")[0], 404)
        self.assertEqual(self.get(host="localhost.evil.example:80")[0], 404)
        key = self.key()
        self.get(self.address + "allow?" + urllib.parse.urlencode({"name": "eve", "key": key}))
        self.assertFalse(Path(self.home, ".ssh").exists())
        listening = subprocess.run(["ss", "-ltnH", f"sport = :{self.port}"], capture_output=True, text=True).stdout
        self.assertEqual([line.split()[3] for line in listening.splitlines()], [f"127.0.0.1:{self.port}"])

    def test_it_can_stay_open_for_one_computer(self):
        self.open_to("127.0.0.1")
        self.assertEqual(self.address, f"http://127.0.0.2:{self.port}/")
        own, ana = f"http://127.0.0.2:{self.port}", {"name": "ana", "key": ""}
        for wrong in (None, "", self.password[:-1], "x" * 32):
            self.assertEqual(self.visit(password=wrong)[0], 401)
            self.assertEqual(self.visit("/allow", wrong, ana, own)[0], 401)
        self.assertIn("<h2>People</h2>", self.visit(password=self.password)[1])
        for origin in (None, "null", "http://evil.example", "http://127.0.0.2"):  # another page in the same browser
            self.assertEqual(self.visit("/allow", self.password, ana, origin)[0], 403)
        self.assertEqual(self.visit(password=self.password, host="evil.example")[0], 404)
        self.assertEqual(self.jobs.cli("people", env={"HOME": str(self.home)})[1], "")
        self.assertIn("Token for ana", self.visit("/allow", self.password, ana, own)[1])
        self.assertEqual(Path(self.jobs.home, "page-password").stat().st_mode & 0o77, 0)
        before = self.password
        self.open_to("127.0.0.1")
        self.assertEqual(self.password, before)

    def test_the_password_works_from_one_computer_only(self):
        self.open_to("127.0.0.3")
        self.assertEqual(self.visit(password=self.password)[0], 403)  # the password works only from that computer
        self.assertEqual(self.visit(password=self.password, sender="127.0.0.3")[0], 200)
        for options in (["--listen", "127.0.0.2"], ["--for", "127.0.0.1"], ["--listen", "127.0.0.2", "--for", "anyone"]):
            self.assertEqual(self.jobs.cli("setup", *options, env={"HOME": str(self.home)})[0], 2, options)

    def test_broken_and_silent_visitors_do_no_harm(self):
        silent = [socket.create_connection(("127.0.0.1", self.port)) for _ in range(60)]
        for text in (b"\0\xff\r\n\r\n", b"GET\r\n\r\n", b"POST / HTTP/1.1\r\nContent-Length: 99999999999999999999\r\n\r\n",
                     b"POST / HTTP/1.1\r\nContent-Length: -1\r\n\r\n", b"A" * 400000):
            with socket.create_connection(("127.0.0.1", self.port)) as visitor:
                try:
                    visitor.sendall(text)
                except OSError:
                    pass
        started = time.time()
        self.assertEqual(self.get()[0], 200)
        self.assertLess(time.time() - started, 10)
        for visitor in silent:
            visitor.close()
        self.server.send_signal(signal.SIGINT)
        self.assertEqual(self.server.wait(timeout=10), 130)


if __name__ == "__main__":
    unittest.main()
