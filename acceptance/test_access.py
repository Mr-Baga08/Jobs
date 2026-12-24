"""Who may use which project, and the review page that people open with their own sign-in link."""
import base64, http.client, re, socket, sqlite3, subprocess, unittest, urllib.parse
from contextlib import closing
from pathlib import Path
import test_people
from support import FAIL_TEST, OK_TEST, Jobs, PageServer, Repo, project
from test_review import Signed


class TwoProjects:
    """ana may use shop, ben may use blog. Each project has one submitted change and one run."""
    def two_projects(self):
        self.jobs = Jobs()
        self.addCleanup(self.jobs.close)
        for name, failing in (("shop", {}), ("blog", {"test_bad.py": FAIL_TEST})):
            repo = Repo()
            self.addCleanup(repo.close)
            repo.commit({"test_a.py": OK_TEST})
            project(self.jobs, repo, name)
            setattr(self, name, repo)
        self.people = Signed(self.jobs, self.shop)
        self.addCleanup(self.people.close)
        self.admin("grant", "ben", "blog")
        self.admin("withdraw", "ben", "shop")
        for name, files in (("shop", {}), ("blog", {"test_bad.py": FAIL_TEST})):
            folder = self.admin("start", name, name + "-work").split()[-1]
            for rel, text in ({"w.txt": "w\n"} | files).items():
                Path(folder, rel).write_text(text)
            self.admin("submit", name, name + "-work")
            self.jobs.cli("combine", name)  # run 1 is of shop, run 2 of blog
    def admin(self, *args, code=0):
        done = self.jobs.cli(*args, env=self.people.env())
        self.assertEqual(done[0], code, f"{args}: {done[1]}{done[2]}")
        return done[1] + done[2]


class CommandAccessTests(TwoProjects, unittest.TestCase):
    def setUp(self):
        self.two_projects()
    def refused(self, command):
        status, said = self.people.ask("ana", command)
        self.assertEqual(status, 400, (command, said))
        return said

    def test_another_project_looks_like_no_project(self):
        for command in ("changes {}", "runs {}", "activity {}", "start {} x", "history {} blog-work", "undo {} blog-work", "update {} blog-work",
                        "submit {} blog-work", "drop {} blog-work", "diff {} blog-work", "comment {} blog-work hi", "approve {} blog-work 0",
                        "notes {} blog-work", "combine {}", "check {} main"):
            theirs, none = self.refused(command.format("blog")), self.refused(command.format("nowhere"))
            self.assertEqual(theirs, "jobs: project 'blog' is not registered\n", command)
            self.assertEqual(none.replace("nowhere", "blog"), theirs, command)

    def test_a_run_of_another_project_looks_like_no_run(self):
        for command in ("log {} unit", "status {}"):
            self.assertEqual(self.refused(command.format(2)), "jobs: there is no run 2\n")
            self.assertEqual(self.refused(command.format(99)), "jobs: there is no run 99\n")
        self.assertEqual(self.people.ask("ana", "status 1")[0], 200)
        self.assertEqual(self.people.ask("ben", "log 2 unit")[0], 200)

    def test_activity_shows_only_granted_projects(self):
        said = self.people.ask("ana", "activity")[1]
        self.assertIn("shop-work", said)
        self.assertNotIn("blog", said)
        self.assertIn("blog", self.admin("activity"))

    def test_git_over_https_is_refused_the_same_way(self):
        for request in ("info/refs?service=git-upload-pack", "info/refs?service=git-receive-pack"):
            said = {}
            for name in ("blog", "nowhere"):
                code, output = self.people.git("ana", "ls-remote", f"{self.people.root}/{name}")
                self.assertNotEqual(code, 0, output)
                said[name] = output.replace(name, "X")
            self.assertEqual(said["blog"], said["nowhere"])
        self.assertNotEqual(self.people.git("ana", "clone", "-q", f"{self.people.root}/blog", "work-ana")[0], 0)
        self.assertEqual(self.people.git("ana", "clone", "-q", f"{self.people.root}/shop", "work-ana")[0], 0)
        code, output = self.people.git("ana", "push", f"{self.people.root}/blog", "HEAD:refs/heads/changes/sneak")
        self.assertNotEqual(code, 0, output)
        self.assertNotIn("sneak", self.admin("changes", "blog"))

    def test_grant_withdraw_and_people(self):
        self.assertEqual(self.admin("people"), "ana shop\nben blog\n")
        self.admin("grant", "ana", "blog")
        self.admin("grant", "ana", "blog")
        self.assertEqual(self.admin("people"), "ana blog shop\nben blog\n")
        self.assertEqual(self.people.ask("ana", "changes blog")[0], 200)
        self.admin("withdraw", "ana", "blog")
        self.assertEqual(self.people.ask("ana", "changes blog")[0], 400)
        self.assertIn("has no access", self.admin("withdraw", "ana", "blog", code=2))
        self.assertIn("there is no person", self.admin("grant", "eve", "blog", code=2))
        self.assertIn("is not registered", self.admin("grant", "ana", "nowhere", code=2))
        self.assertRegex(self.admin("activity", "blog"), r"grant[\s\S]*withdraw")
        self.admin("revoke", "ana")
        self.admin("token", "ana")
        self.assertEqual(self.admin("people"), "ana\nben blog\n")  # a new person starts with nothing


@unittest.skipUnless(test_people.SSHD, "needs an SSH server program")
class SshAccessTests(unittest.TestCase):
    PEOPLE = test_people.PeopleTests
    setUp, start_server, key, admin, ssh_options = PEOPLE.setUp, PEOPLE.start_server, PEOPLE.key, PEOPLE.admin, PEOPLE.ssh_options
    ssh, git, clone = PEOPLE.ssh, PEOPLE.git, PEOPLE.clone

    def test_fetch_and_push_need_access(self):
        self.assertEqual(self.clone("ana")[0], 0)
        self.assertEqual(self.admin("withdraw", "ana", "shop")[0], 0)
        for how in (("fetch",), ("push", "origin", "HEAD:refs/heads/changes/x")):
            code, said = self.git("ana", *how)
            self.assertNotEqual(code, 0)
            self.assertIn("project 'shop' is not registered", said)
        self.assertIn("project 'nowhere' is not registered", self.clone("ben", "nowhere")[1])
        self.assertIn("project 'shop' is not registered", self.ssh("ana", "changes", "shop")[2])
        self.assertEqual(self.admin("changes", "shop")[1], "")
        self.assertIn("the page is not open", self.ssh("ana", "page")[2])


class ReviewPageTests(TwoProjects, PageServer, unittest.TestCase):
    def setUp(self):
        self.two_projects()
        self.home = self.people.home  # already made, so not prepare()
        with socket.socket() as free:
            free.bind(("127.0.0.1", 0))
            self.port = free.getsockname()[1]
        self.start({})
        self.open_to("127.0.0.3")  # the administrator's computer; everybody else comes from 127.0.0.1
    def link(self, person):
        status, said = self.people.ask(person, "page")
        self.assertEqual(status, 200, said)
        return said.split()[0]
    def fetch(self, path, cookie="", form=None, origin="own", headers={}, sender="127.0.0.1", password=None):
        connection = http.client.HTTPConnection("127.0.0.2", self.port, timeout=10, source_address=(sender, 0))
        sent = dict(headers, **({"Cookie": cookie} if cookie else {}))
        if form is not None and origin:
            sent["Origin"] = f"http://127.0.0.2:{self.port}" if origin == "own" else origin
        if password:
            sent["Authorization"] = "Basic " + base64.b64encode(f"jobs:{password}".encode()).decode()
        try:
            connection.request("GET" if form is None else "POST", path, None if form is None else urllib.parse.urlencode(form), sent)
            reply = connection.getresponse()
            return reply.status, reply.read().decode(), reply.headers.get("Set-Cookie", "")
        finally:
            connection.close()
    def sign_in(self, person, headers={}):
        status, _, cookie = self.fetch(urllib.parse.urlparse(self.link(person)).path, headers=headers)
        self.assertEqual(status, 200)
        return cookie

    def test_the_link_opens_the_persons_own_projects(self):
        link = self.link("ana")
        self.assertRegex(link, rf"^http://127\.0\.0\.2:{self.port}/sign-in/[0-9a-f]{{32}}$")
        status, page, cookie = self.fetch(urllib.parse.urlparse(link).path)
        self.assertIn('http-equiv="refresh"', page)
        for part in ("HttpOnly", "SameSite=Strict", "Path=/"):
            self.assertIn(part, cookie)
        self.assertNotIn("Secure", cookie)
        cookie = cookie.split(";")[0]
        start = self.fetch("/", cookie)[1]
        self.assertIn('href="project/shop"', start)
        self.assertNotIn("blog", start)
        self.assertNotIn("People", start)
        page = self.fetch("/project/shop", cookie)[1]
        self.assertIn("shop-work", page)
        self.assertNotIn("Test now", page)
        self.assertIn("<h1>Run 1</h1>", self.fetch("/run/1", cookie)[1])
        for path, said in (("project/blog", "project &#39;blog&#39; is not registered"), ("project/blog/change/blog-work", "project &#39;blog&#39; is not registered"),
                           ("project/nowhere", "project &#39;nowhere&#39; is not registered"), ("run/2", "there is no run 2"), ("run/99", "there is no run 99")):
            page = self.fetch("/" + path, cookie)[1]
            self.assertIn(said, page, path)
            self.assertNotIn("blog-work</h1>", page)
        kept = b"".join(file.read_bytes() for file in Path(self.jobs.home).glob("jobs.sqlite*"))
        self.assertNotIn(link.rsplit("/", 1)[1].encode(), kept)

    def test_everyday_actions_show_their_commands(self):
        cookie = self.sign_in("ana").split(";")[0]
        page = self.fetch("/project/shop", cookie)[1]
        self.assertRegex(page, r"git clone \S+@127\.0\.0\.2:shop")
        self.assertIn("git push -u origin changes/proj-12-short-name", page)
        self.people.push("ana", "mine", {"m.txt": "m\n"})
        page = self.fetch("/project/shop/change/mine", cookie)[1]
        self.assertIn("<h2>Next step</h2>", page)
        self.assertIn("git push origin --delete changes/mine", page)
        self.assertNotIn("Drop shop-work", self.fetch("/project/shop/change/shop-work", cookie)[1])  # not hers
        said = self.fetch("/project/shop/change/shop-work/drop", cookie, {})[1]
        self.assertIn("only they can alter it", said)
        said = self.fetch("/project/shop/change/mine/drop", cookie, {})[1]
        self.assertIn("Dropped mine.", said)
        self.assertNotIn("mine", self.admin("changes", "shop"))

    def test_people_add_their_own_key_and_token(self):
        cookie = self.sign_in("ana").split(";")[0]
        self.assertIn("Your access", self.fetch("/", cookie)[1])
        subprocess.run(["ssh-keygen", "-q", "-t", "ed25519", "-N", "", "-f", f"{self.jobs.scratch}/ana-laptop"], check=True)
        key = Path(self.jobs.scratch, "ana-laptop.pub").read_text()
        self.assertIn("Your key is added.", self.fetch("/account/key", cookie, {"key": key})[1])
        self.assertIn(key.split()[1], Path(self.home, ".ssh/authorized_keys").read_text())
        said = self.fetch("/account/token", cookie, {})[1]
        token = re.search(r"shown only now: ([0-9a-f]{32})", said).group(1)
        self.assertNotIn(token, self.fetch("/", cookie)[1])
        self.assertIn("own key", self.admin("activity"))

    def test_reviewers_fetch_exactly_what_a_run_tested(self):
        cookie = self.sign_in("ana").split(";")[0]
        self.assertIn("git fetch origin runs/1", self.fetch("/run/1", cookie)[1])
        self.people.push("ana", "mine", {"m.txt": "m\n"})
        self.people.git("ana", "fetch", "-q", "origin", "runs/1")
        files = self.people.git("ana", "ls-tree", "--name-only", "FETCH_HEAD")[1].split()
        self.assertIn("w.txt", files)  # shop-work, which run 1 combined
        self.assertNotIn("m.txt", files)
        status, said = self.people.git("ana", "push", "--force", "origin", "changes/mine:refs/heads/runs/1")
        self.assertNotEqual(status, 0, said)
        self.assertIn("push to changes/NAME instead", said)

    def test_a_push_says_where_to_review_it(self):
        self.people.push("ana", "first", {"f.txt": "f\n"})
        Path(self.people.home, "work-ana/g.txt").write_text("g\n")
        self.people.git("ana", "add", "-A")
        self.people.git("ana", "commit", "-q", "-m", "more")
        said = self.people.git("ana", "push", "origin", "changes/first")[1]
        self.assertIn(f"review it at http://127.0.0.2:{self.port}/project/shop/change/first", said)

    def test_comment_and_approve_as_oneself_only(self):
        cookie = self.sign_in("ana").split(";")[0]
        page = self.fetch("/project/shop/change/shop-work", cookie)[1]
        version = re.search(r'name="version" value="([0-9a-f]+)"', page).group(1)
        said = self.fetch("/project/shop/change/shop-work/approve", cookie, {"version": version})[1]
        self.assertIn(f"You approved shop-work at {version[:12]}.", said)
        self.fetch("/project/shop/change/shop-work/comment", cookie, {"text": "from the page"})
        self.assertRegex(self.admin("notes", "shop", "shop-work"), r"ana[\s\S]*from the page")
        own = self.people.push("ana", "mine", {"m.txt": "m\n"})
        page = self.fetch("/project/shop/change/mine", cookie)[1]
        self.assertNotIn("<button>Approve", page)
        self.assertIn("Somebody else must approve this change, because it is yours.", page)
        said = self.fetch("/project/shop/change/mine/approve", cookie, {"version": own})[1]
        self.assertIn("somebody else must approve mine", said)
        for path in ("/project/blog/change/blog-work/comment", "/project/blog/change/blog-work/approve"):
            self.assertIn("is not registered", self.fetch(path, cookie, {"text": "x", "version": "y"})[1])
        self.assertNotIn("ana", self.admin("notes", "blog", "blog-work"))

    def test_everything_else_stays_for_the_administrator(self):
        cookie = self.sign_in("ana").split(";")[0]
        before = self.admin("people"), self.admin("activity")
        for action, form in (("allow", {"name": "eve", "key": ""}), ("access", {"name": "ana", "project-blog": "on"}), ("token", {"name": "ben"}),
                             ("revoke", {"name": "ben"}), ("remove", {"name": "blog"}), ("project", {"name": "x", "repository": "/", "policy": ""}),
                             ("project/shop/test", {})):
            page = self.fetch("/" + action, cookie, form)[1]
            self.assertNotIn("<h2>People</h2>", page, action)
            self.assertRegex(page, "Nothing to show|only the administrator", action)
        self.assertEqual((self.admin("people"), self.admin("activity")), before)

    def test_strangers_and_other_web_pages_are_refused(self):
        cookie = self.sign_in("ana").split(";")[0]
        for wrong in ("", "jobs=", "jobs=" + "0" * 32, "other=" + cookie[5:]):
            status, page, _ = self.fetch("/project/shop", wrong)
            self.assertEqual(status, 403, wrong)
            self.assertNotIn("shop-work", page)
            self.assertIn("@127.0.0.2 page</code></pre>\n<p>and open the link it prints", page)
        self.assertEqual(self.fetch("/sign-in/" + "0" * 32)[0], 403)
        for origin in (None, "null", "http://evil.example"):
            self.assertEqual(self.fetch("/project/shop/change/shop-work/comment", cookie, {"text": "forged"}, origin)[0], 403)
        self.assertNotIn("forged", self.admin("notes", "shop", "shop-work"))

    def test_links_end_by_expiry_revoke_and_withdraw(self):
        link = urllib.parse.urlparse(self.link("ana")).path
        cookie = self.sign_in("ana").split(";")[0]
        with closing(sqlite3.connect(Path(self.jobs.home, "jobs.sqlite"))) as store, store:
            hours = store.execute("SELECT (julianday(max(expires)) - julianday('now')) * 24 FROM sign_in_links").fetchone()[0]
            self.assertAlmostEqual(hours, 12, delta=0.1)
            store.execute("UPDATE sign_in_links SET expires = datetime('now', '-1 second')")
        self.assertEqual((self.fetch(link)[0], self.fetch("/", cookie)[0]), (403, 403))
        cookie = self.sign_in("ana").split(";")[0]
        self.admin("withdraw", "ana", "shop")
        self.assertIn("You have no projects", self.fetch("/", cookie)[1])
        self.assertIn("is not registered", self.fetch("/project/shop", cookie)[1])
        self.admin("revoke", "ana")
        self.assertEqual(self.fetch("/", cookie)[0], 403)

    def test_the_settings_page_grants_and_withdraws(self):
        page = self.fetch("/", sender="127.0.0.3", password=self.password)[1]
        self.assertRegex(page, r'name="project-blog"> blog')
        self.assertRegex(page, r'name="project-shop" checked> shop')
        own = dict(sender="127.0.0.3", password=self.password)
        said = self.fetch("/access", form={"name": "ana", "project-blog": "on"}, **own)[1]
        self.assertIn("Saved the projects of ana.", said)
        self.assertEqual(self.admin("people"), "ana blog\nben blog\n")

    def test_forwarding_headers_never_make_an_administrator(self):
        forged = {"X-Forwarded-For": "127.0.0.3", "X-Real-IP": "127.0.0.3", "Forwarded": "for=127.0.0.3", "X-Forwarded-Proto": "https"}
        status, page, _ = self.fetch("/", headers=forged, password=self.password)
        self.assertEqual(status, 403)
        self.assertNotIn("People", page)
        cookie = self.sign_in("ana").split(";")[0]
        self.assertNotIn("<h2>People</h2>", self.fetch("/", cookie, headers=forged, password=self.password)[1])

    def test_a_public_address_is_used_in_links(self):
        Path(self.jobs.home, "page-public-address").write_text("https://jobs.example.com/\n")
        link = self.link("ana")
        self.assertRegex(link, r"^https://jobs\.example\.com/sign-in/[0-9a-f]{32}$")
        behind = {"X-Forwarded-Proto": "https"}  # what the web server on this computer adds
        cookie = self.fetch(urllib.parse.urlparse(link).path, headers=behind)[2]
        self.assertIn("; Secure", cookie)
        self.assertNotIn("Secure", self.fetch(urllib.parse.urlparse(link).path, headers=behind, sender="127.0.0.4")[2])
        path, cookie = "/project/shop/change/shop-work/comment", cookie.split(";")[0]
        self.assertIn("Comment added", self.fetch(path, cookie, {"text": "from outside"}, "https://jobs.example.com")[1])
        self.assertEqual(self.fetch(path, cookie, {"text": "forged"}, "https://evil.example")[0], 403)

    def test_jobs_page_says_when_the_page_is_not_open(self):
        self.server.send_signal(2)
        self.server.wait(timeout=10)
        self.assertFalse(Path(self.jobs.home, "page-address").exists())
        status, said = self.people.ask("ana", "page")
        self.assertEqual(status, 400)
        self.assertIn("the page is not open", said)
        self.assertIn("for people who sign in", self.admin("page", code=2))


if __name__ == "__main__":
    unittest.main()
