"""What makes Jobs a hybrid: changes are edits that can be taken in any order, and without their neighbours."""
import itertools, json, os, unittest
from pathlib import Path
from support import OK_TEST, FAIL_TEST, Jobs, Repo, project

C_FILE = "int one(void) {\n    return 1;\n}\n\nint two(void) {\n    return 2;\n}\n"
APP = "def start():\n    return 'start'\n\n\ndef stop():\n    return 'stop'\n"


class Hybrid(unittest.TestCase):
    def setUp(self):
        self.repo = Repo()
        self.repo.commit({"test_base.py": OK_TEST, "app.py": APP, "lib.c": C_FILE, "notes.txt": "1\n2\n3\n4\n5\n"})
        self.addCleanup(self.repo.close)
        self.fresh()
    def fresh(self):
        self.j = Jobs()
        self.addCleanup(self.j.close)
        project(self.j, self.repo)
    def cmd(self, *args, code=0):
        got, out, err = self.j.cli(*args)
        self.assertEqual(got, code, f"{args}: {out}{err}")
        return out + err
    def folder(self, name):
        return Path(self.j.home, "workspaces/proj", name)
    def edit(self, name, edits):
        """Each edit is (file, old text, new text). An empty old text replaces the whole file."""
        if not self.folder(name).exists():
            self.cmd("start", "proj", name)
        for file, old, new in edits:
            path = self.folder(name) / file
            if old:
                self.assertIn(old, path.read_text())
            path.write_text(path.read_text().replace(old, new, 1) if old else new)
    def submit(self, name, *edits):
        self.edit(name, edits)
        return json.loads(self.cmd("submit", "proj", name, "--json"))["warnings"]
    def combine(self):
        data = json.loads(self.j.cli("combine", "proj", "--json")[1])
        return data["run_id"], {c["name"]: (c["outcome"], c["reason"]) for c in data["changes"]}
    def files(self, run):
        head = self.j.status(run)[1]["head"]
        self.cmd("export", str(run), f"run-{run}")
        self.assertEqual(self.repo.sha(f"run-{run}"), head)
        return {path: self.repo.git("show", f"{head}:{path}") for path in self.repo.git("ls-tree", "-r", "--name-only", head).splitlines()}

    def test_every_order_gives_the_same_commit(self):
        edits = {"a": ("lib.c", "int two", "int low(void) {\n    return 0;\n}\n\nint two"),
                 "b": ("lib.c", "int two", "int high(void) {\n    return 9;\n}\n\nint two"),
                 "c": ("lib.c", "return 2", "return 22")}
        heads = set()
        for order in itertools.permutations(edits):
            self.fresh()
            for name in order:
                self.submit(name, edits[name])
            run, outcomes = self.combine()
            self.assertEqual({outcome for outcome, _ in outcomes.values()}, {"included"})
            heads.add(self.j.status(run)[1]["tree"])
        self.assertEqual(len(heads), 1)
    def test_a_change_lands_without_the_one_it_was_built_on(self):
        self.submit("bad", ("notes.txt", "1\n", "one\n"), ("test_bad.py", "", FAIL_TEST))
        self.edit("good", [])
        self.cmd("update", "proj", "good", "--with", "bad")
        self.submit("good", ("lib.c", "return 1", "return 11"))
        run, outcomes = self.combine()
        self.assertEqual((outcomes["bad"][0], outcomes["good"]), ("failed", ("included", "without bad")))
        files = self.files(run)
        self.assertNotIn("test_bad.py", files)
        self.assertTrue(files["notes.txt"].startswith("1") and "return 11" in files["lib.c"])
        # The history must not claim that the other work is there, or Git would never bring it in later.
        self.assertNotIn(self.submitted("bad"), self.repo.git("rev-list", f"run-{run}").split())
        self.repo.advance("main", f"run-{run}")
        self.submit("bad", ("test_bad.py", "", OK_TEST))
        run, outcomes = self.combine()
        self.assertEqual(outcomes, {"bad": ("included", "")})  # the good change has landed
        self.assertTrue({"test_bad.py"} <= set(self.files(run)))
    def submitted(self, name):
        changes = json.loads(self.cmd("changes", "proj", "--json"))
        return next(change["submitted"] for change in changes if change["name"] == name)
    def test_a_change_brings_what_it_needs(self):
        for needs in ("name", "lines"):
            with self.subTest(needs=needs):
                self.fresh()
                self.submit("helper", ("app.py", "def stop", "def helper():\n    return 'help'\n\n\ndef stop"))
                self.edit("user", [])
                self.cmd("update", "proj", "user", "--with", "helper")
                self.submit("user", ("lib.c", "return 1", "return helper") if needs == "name" else ("app.py", "'help'", "'more help'"))
                self.cmd("drop", "proj", "helper")
                run, outcomes = self.combine()
                self.assertEqual(outcomes, {"user": ("included", "needs and includes helper")})
                self.assertIn("def helper", self.files(run)["app.py"])
                self.repo.git("branch", "-D", f"run-{run}")
    def test_a_newer_version_of_shared_work_wins(self):
        self.submit("first", ("notes.txt", "1\n", "one\n"))
        self.edit("second", [])
        self.cmd("update", "proj", "second", "--with", "first")
        self.submit("second", ("notes.txt", "one\n", "one\n1.5\n"))
        self.submit("first", ("app.py", "'start'", "'begin'"))
        run, outcomes = self.combine()
        self.assertEqual([outcome for outcome, _ in outcomes.values()], ["included"] * 2)
        files = self.files(run)
        self.assertTrue(files["notes.txt"].startswith("one\n1.5\n2") and "'begin'" in files["app.py"])
    def test_squashed_work_counts_as_landed(self):
        self.submit("a", ("lib.c", "return 1", "return 11"))
        run, _ = self.combine()
        self.cmd("export", str(run), "ready")
        self.repo.git("merge", "--squash", "-q", "ready")
        self.repo.git("commit", "-q", "-m", "squashed")
        self.assertEqual(self.combine(), (None, {}))
    def test_a_conflict_with_the_target_is_told_at_submit(self):
        self.edit("a", [("notes.txt", "3\n", "three\n")])
        self.repo.commit({"notes.txt": "1\n2\nIII\n4\n5\n"})
        self.assertEqual(self.submit("a"), ["conflicts with main in notes.txt"])
        self.assertEqual(self.combine(), (None, {"a": ("conflict", "notes.txt")}))
        self.cmd("update", "proj", "a", code=1)
        self.assertIn("\nIII\n", (self.folder("a") / "notes.txt").read_text())
    def test_removed_functions_in_use_are_told_in_any_language(self):
        self.submit("a", ("lib.c", "int two(void)", "int zwei(void)"))
        self.assertEqual(self.submit("b", ("main.c", "", "int main(void) {\n    return two();\n}\n")),
                         ["uses two, which a removes"])
    def test_taking_back_shared_work_does_not_lose_it(self):
        self.submit("a", ("notes.txt", "1\n", "one\n"))
        self.submit("a", ("notes.txt", "5\n", "five\n"))
        self.edit("b", [])
        self.cmd("update", "proj", "b", "--with", "a")
        self.submit("b", ("lib.c", "return 1", "return 11"))
        taken_back = self.submitted("a")
        self.cmd("undo", "proj", "a")
        self.submit("a")
        run, _ = self.combine()
        self.assertEqual(self.files(run)["notes.txt"], "one\n2\n3\n4\n5")
        self.repo.advance("main", f"run-{run}")
        self.cmd("undo", "proj", "a", "--to", taken_back)
        self.submit("a")
        run, outcomes = self.combine()
        self.assertEqual(outcomes, {"a": ("included", "")})
        self.assertIn("five", self.files(run)["notes.txt"])


if __name__ == "__main__":
    unittest.main()
