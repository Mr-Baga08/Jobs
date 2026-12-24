"""The review pages of `jobs setup`: what they show, what their buttons do, and that nothing from outside gets through."""
import getpass, html, os, re, sqlite3, unittest, urllib.parse
from contextlib import closing
from pathlib import Path
from support import FAIL_TEST, OK_TEST, Jobs, PageServer, Repo, project

SAYS = 'import unittest\n\nclass SayTests(unittest.TestCase):\n    def test_it(self):\n        print({!r})\n'
EVIL = '<script>alert(1)</script> <img src=x onerror=1> "&\''
ESCAPED = html.escape(EVIL).replace("&#x27;", "&#39;")  # the way the page writes a quote


class PageTests(PageServer, unittest.TestCase):
    settings = {}
    def setUp(self):
        self.repo, self.jobs = Repo(), Jobs()
        self.addCleanup(self.repo.close)
        self.addCleanup(self.jobs.close)
        self.repo.commit({"test_base.py": OK_TEST})
        project(self.jobs, self.repo, "shop", settings=self.settings)
        self.prepare()
        self.start({})
    def cmd(self, *args, code=0):
        found, out, err = self.jobs.cli(*args)
        self.assertEqual(found, code, f"{args}: {out}{err}")
        return out + err
    def make(self, name, files, submit=True, where="shop"):
        folder = next(word for word in self.cmd("start", where, name).split() if os.path.isdir(word))
        for path, text in files.items():
            Path(folder, path).parent.mkdir(parents=True, exist_ok=True)
            Path(folder, path).write_bytes(text if isinstance(text, bytes) else text.encode())
        if submit:
            self.cmd("submit", where, name)
    def combine(self):
        self.jobs.cli("combine", "shop")  # it exits with 1 if a change failed
    def give(self, name, person):
        with closing(sqlite3.connect(Path(self.jobs.home, "jobs.sqlite"))) as store, store:
            store.execute("UPDATE changes SET owner = ? WHERE name = ?", (person, name))
    def page(self, path):
        code, page = self.get(self.address + path)
        self.assertEqual(code, 200, path)
        return page
    def press(self, path, **form):
        page = self.get(self.address + path, form)[1]
        return re.search(r'class="notice (done|failed)"[^>]*>(.*?)</p>', page, re.S).groups(), page
    def version(self, name):
        return re.search(r'<code>([0-9a-f]{40})</code>', self.page(f"project/shop/change/{name}")).group(1)
    def record(self):
        return self.cmd("activity"), self.cmd("notes", "shop", "ana-work"), self.cmd("changes", "shop")

    def test_a_project_shows_its_changes_and_runs(self):
        self.make("add-b", {"test_b.py": OK_TEST})
        self.make("wip", {"notes.txt": "later\n"}, submit=False)
        self.combine()
        page = self.page("project/shop")
        self.assertIn('<a href="../project/shop/change/add-b">add-b</a>', page)
        self.assertRegex(page, rf"add-b</a></td><td>{getpass.getuser()}</td><td>main</td><td>included</td>")
        self.assertRegex(page, r"wip</a></td><td>[^<]*</td><td>main</td><td>in progress</td>")
        self.assertRegex(page, r'<a href="\.\./run/1">1</a></td><td>[\d: -]+ UTC</td><td>main</td><td>VERIFIED</td>')
        self.assertIn('action="../project/shop/test"', page)
        self.assertNotIn("{{", page)

    def test_an_empty_project_says_so(self):
        page = self.page("project/shop")
        self.assertIn("There are no changes.", page)
        self.assertIn("There are no runs.", page)

    def test_a_change_shows_its_difference(self):
        self.make("fix", {"README.md": "changed\n", "new.txt": "one\ntwo\n"})
        page = self.page("project/shop/change/fix")
        self.assertIn('<span class="added">+two\n</span>', page)
        self.assertIn('<span class="removed">-base\n</span>', page)
        self.assertIn('<span class="added">+changed\n</span>', page)
        self.assertNotIn('class="added">+++', page)  # the file headers are not additions
        self.assertIn('<label for="comment">Comment</label>', page)
        self.assertIn(f"<dd>{getpass.getuser()}</dd>", page)
        self.assertIn("<dd>submitted</dd>", page)
        self.assertIn("There are no notes.", page)
        self.assertIn('<a href="../../../project/shop">shop</a>', page)
        self.assertIn('<a class="brand" href="../../../">', page)
        self.assertIn(self.cmd("diff", "shop", "fix").splitlines()[0].split()[1], page)

    def test_a_change_that_is_not_submitted_has_no_difference(self):
        self.make("wip", {"a.txt": "a\n"}, submit=False)
        page = self.page("project/shop/change/wip")
        self.assertIn("<dd>in progress</dd>", page)
        self.assertNotIn("<h2>Difference</h2>", page)
        self.assertNotIn("<button>Approve", page)

    def test_comments_and_approvals(self):
        self.make("ana-work", {"a.txt": "a\n"})
        self.give("ana-work", "ana")
        (outcome, said), page = self.press("project/shop/change/ana-work/comment", text="Looks good\r\nto me")
        self.assertEqual(outcome, "done")
        self.assertIn("Looks good\nto me", page)
        self.assertIn("commented", page)
        self.assertIn("Looks good", self.cmd("notes", "shop", "ana-work"))
        self.assertEqual(self.press("project/shop/change/ana-work/comment", text="  ")[0][0], "failed")
        version = self.version("ana-work")
        (outcome, said), page = self.press("project/shop/change/ana-work/approve", version=version)
        self.assertEqual((outcome, said), ("done", f"You approved ana-work at {version[:12]}."))
        self.assertIn("<dd>" + getpass.getuser() + "</dd>", page.split("Approved by")[1])
        self.assertRegex(self.cmd("notes", "shop", "ana-work"), rf"{version[:12]}")
        self.assertIn("approve", self.cmd("activity"))

    def test_nobody_approves_their_own_change(self):
        self.make("mine", {"a.txt": "a\n"})
        self.assertNotIn("<button>Approve", self.page("project/shop/change/mine"))
        (outcome, said), _ = self.press("project/shop/change/mine/approve", version=self.version("mine"))
        self.assertEqual(outcome, "failed")
        self.assertIn("Nothing was changed: somebody else must approve mine", said)

    def test_an_outdated_version_cannot_be_approved(self):
        self.make("ana-work", {"a.txt": "a\n"})
        self.give("ana-work", "ana")
        old = self.version("ana-work")
        folder = Path(self.cmd("start", "shop", "other").split()[-1]).parent / "ana-work"
        (folder / "a.txt").write_text("b\n")
        self.cmd("submit", "shop", "ana-work")
        self.assertNotEqual(self.version("ana-work"), old)
        (outcome, said), page = self.press("project/shop/change/ana-work/approve", version=old)
        self.assertEqual(outcome, "failed")
        self.assertIn("read that one first", said)
        self.assertNotIn("approved", self.cmd("notes", "shop", "ana-work"))
        self.assertEqual(self.press("project/shop/change/ana-work/approve")[0][0], "failed")  # no version at all

    def test_what_people_write_is_never_taken_for_page_text(self):
        evil_file = "<b>evil</b>.txt"
        self.make("ana-work", {evil_file: EVIL + "\n", "bytes.bin": b"\xff\xfe\xc0\xbc<b>\n", "test_say.py": SAYS.format(EVIL)})
        self.give("ana-work", "<i>ana</i>")
        self.press("project/shop/change/ana-work/comment", text=EVIL)
        self.combine()
        pages = [self.page(path) for path in ("", "project/shop", "project/shop/change/ana-work", "run/1")]
        for page in pages:
            for raw in ("<script", "<img", "<b>evil", "<i>ana", "<b>\xfe"):
                self.assertNotIn(raw, page)
        self.assertEqual(self.get(self.address + "project/shop/change/ana-work")[0], 200)
        self.assertIn(ESCAPED, pages[2])
        self.assertIn("&lt;b&gt;evil&lt;/b&gt;.txt", pages[2])
        self.assertIn("&lt;i&gt;ana&lt;/i&gt;", pages[1])
        self.assertIn(ESCAPED, pages[3])  # what a check printed
        failed = self.press("project/shop/change/ana-work/comment", text="")[1]
        self.assertNotIn("<script", failed)
        retyped = self.press("project/shop/change/ana-work/comment", text=EVIL + " " * 20000)[1]
        self.assertIn(ESCAPED, retyped)  # too long: nothing saved, text kept
        self.assertNotIn("<script", retyped)

    def test_a_run_shows_its_checks_and_logs(self):
        self.make("bad", {"test_bad.py": FAIL_TEST})
        self.combine()
        page = self.page("run/1")
        data = self.jobs.status(1)[1]
        self.assertIn("<h1>Run 1</h1>", page)
        self.assertIn(f"<dd>{html.escape(data['checks'][0]['reason'])}</dd>", page)
        self.assertIn(data["base"], page)
        self.assertIn(data["head"], page)
        self.assertIn("<h2>unit</h2>", page)
        self.assertIn("<dd>fail</dd>", page)
        self.assertIn("AssertionError", page)
        self.assertIn("NOT VERIFIED", page)
        self.assertIn('<a href="../project/shop">shop</a>', page)
        self.assertRegex(self.page("project/shop"), r"bad</a></td><td>[^<]*</td><td>main</td><td>failed</td><td>[^<]+</td>")

    def test_a_long_log_and_a_long_patch_are_cut(self):
        self.make("big", {"test_big.py": SAYS.format("x" * 300000), "data.txt": "y" * 300000 + "\n"})
        self.combine()
        run = self.page("run/1")
        self.assertIn("[Cut after 200,000 bytes. To see all of it, run: jobs log 1 unit]", run)
        self.assertLess(len(run), 260000)
        patch = self.page("project/shop/change/big")
        self.assertIn("[Cut after 200,000 bytes. To see all of it, run: jobs diff shop big]", patch)
        self.assertLess(len(patch), 460000)
        self.make("small", {"s.txt": "s\n"})
        self.assertNotIn("Cut after", self.page("project/shop/change/small"))

    def test_names_and_numbers_are_checked(self):
        for path, said in (("project/..%2f..", "not a valid name"), ("project/a%20b", "not a valid name"), ("project/", "not a valid name"),
                           ("project/%3Cb%3E", "not a valid name"), ("project/nowhere", "no project nowhere"), ("project/shop/change/nowhere", "no change nowhere in shop"),
                           ("project/shop/change/..", "not a valid name"), ("project/shop/change/", "not a valid name"), ("project/shop/change/%00", "not a valid name"),
                           ("run/abc", "not a run number"), ("run/", "not a run number"), ("run/99", "no run 99"), ("run/" + "1" * 19, "not a run number"),
                           ("run/-1", "not a run number"), ("run/1/", "no page"), ("project/shop/other", "no page"), ("project/shop/change/x/y/z", "no page"),
                           ("run/1/test", "no page"), ("project/shop/comment", "no page"), ("project/shop/change/x/test", "no page"), ("project", None)):
            code, page = self.get(self.address + path)
            self.assertEqual(code, 200, path)
            if said:
                self.assertIn(said, page, path)
                self.assertIn('<a class="brand" href="', page)
        for path in ("project/nowhere/test", "project/shop/change/nowhere/comment", "project/shop/change/nowhere/approve", "run/9/test", "project/../x/test"):
            self.assertIn("Nothing to show", self.get(self.address + path, {"text": "x", "version": "y"})[1], path)
        self.assertEqual(self.get()[0], 200)
        self.assertIn('<a class="brand" href="../">', self.page("project/nowhere?x=1"))

    def test_looking_changes_nothing(self):
        self.make("ana-work", {"a.txt": "a\n"})
        self.give("ana-work", "ana")
        before = self.record()
        version = self.version("ana-work")
        for button in ("test", "change/ana-work/comment", "change/ana-work/approve"):
            self.assertEqual(self.get(self.address + f"project/shop/{button}?text=hello&version={version}")[0], 200)
        self.get(self.address + "project/shop")
        self.get(self.address + "run/1")
        self.assertEqual(self.record(), before)
        self.assertNotIn("hello", self.cmd("notes", "shop", "ana-work"))

    def test_a_button_without_a_job_changes_nothing(self):
        before = self.record()
        for path in ("project/shop", "project/shop/change/ana-work", "run/1"):
            self.get(self.address + path, {"text": "x"})
        self.assertEqual(self.record(), before)

    def test_testing_now_follows_the_policy(self):
        (outcome, said), _ = self.press("project/shop/test")
        self.assertEqual((outcome, said), ("done", "There are no submitted changes to test."))
        self.make("add-b", {"test_b.py": OK_TEST})
        (outcome, said), _ = self.press("project/shop/test")
        self.assertEqual(outcome, "done")
        self.assertIn("main: the policy of shop has testing after a submit turned off.", said)
        self.assertNotIn(" test ", self.cmd("activity"))

    def test_testing_now_starts_when_the_policy_wants_it(self):
        project(self.jobs, self.repo, "auto", settings={"test_after_submit": True})
        self.make("d", {"d.txt": "d\n"}, where="auto")
        (outcome, said), _ = self.press("project/auto/test")
        self.assertEqual(outcome, "done")
        self.assertRegex(said, r"^main: (Testing it together|The tests could not start by themselves)")
        self.assertNotIn("turned off", said)

    def crawl(self, fetch, start):
        """Every address that any page links to or posts to, from the first page on. Each must lead to a page that is there."""
        seen, queue = set(), [start]
        while queue:
            address = queue.pop()
            if address in seen:
                continue
            seen.add(address)
            code, page = fetch(address)
            self.assertEqual(code, 200, address)
            self.assertNotIn("Nothing to show", page, address)
            for target in re.findall(r'(?:href|action)="([^"]*)"', page):
                self.assertFalse(re.match(r"(/|\w+:)", target), f"{target} on {address} is not relative")
                queue.append(urllib.parse.urljoin(address, html.unescape(target)))
        return seen

    def full_set(self):
        self.make("add-b", {"test_b.py": OK_TEST})
        self.make("bad", {"test_bad.py": FAIL_TEST})
        self.give("bad", "ana")
        self.make("wip", {"w.txt": "w\n"}, submit=False)
        self.combine()

    def test_every_link_leads_to_a_page_under_the_secret(self):
        self.full_set()
        seen = self.crawl(lambda address: self.get(address), self.address)
        for path in ("", "project/shop", "project/shop/change/bad", "project/shop/change/wip", "run/1", "run/2", "project/shop/test", "project/shop/change/bad/approve"):
            self.assertIn(self.address + path, seen)

    def test_every_link_leads_to_a_page_when_it_stays_open(self):
        self.full_set()
        self.open_to("127.0.0.1")
        root = f"http://127.0.0.2:{self.port}/"
        seen = self.crawl(lambda address: self.visit(address[len(root) - 1:], self.password), root)
        for path in ("", "project/shop", "project/shop/change/bad", "run/1"):
            self.assertIn(root + path, seen)
        own = f"http://127.0.0.2:{self.port}"
        self.assertEqual(self.visit("/project/shop/change/bad/comment", None, {"text": "x"}, own)[0], 401)
        self.assertEqual(self.visit("/project/shop/change/bad/comment", self.password, {"text": "x"}, "http://evil.example")[0], 403)
        self.assertIn("done", self.visit("/project/shop/change/bad/comment", self.password, {"text": "hi there"}, own)[1])
        self.assertIn("hi there", self.visit("/project/shop/change/bad", self.password)[1])

    def test_the_pages_load_nothing_and_run_nothing(self):
        self.full_set()
        for path in ("project/shop", "project/shop/change/bad", "run/1"):
            page = self.page(path)
            own = re.sub(r"<(pre|dd|td|p|span)[^>]*>.*?</\1>", "", page, flags=re.S)  # what the page itself says, not what people wrote
            for forbidden in ("<script", "src=", "http://", "https://", "@import", "url(", "javascript:"):
                self.assertNotIn(forbidden, own, forbidden)
            self.assertNotRegex(own, r"\son\w+=")
            self.assertIn('<meta name="viewport"', page)


if __name__ == "__main__":
    unittest.main()
