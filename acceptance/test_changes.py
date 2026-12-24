import json, os, stat, unittest
from pathlib import Path
from support import Repo, Jobs, project, OK_TEST, FAIL_TEST

TOTAL = ("import glob, os, unittest\n\nclass TotalTests(unittest.TestCase):\n    def test_at_most_one(self):\n        "
         "here = os.path.dirname(os.path.abspath(__file__))\n        self.assertLess(len(glob.glob(os.path.join(here, 'slot_*.txt'))), 2)\n")
UNITTEST = ("import unittest\nfrom calc import {0}_fn\n\nclass T(unittest.TestCase):\n"
            "    def test_it(self):\n        self.assertEqual({0}_fn(), {1})\n")


def put(folder, rel, data):
    Path(folder, rel).parent.mkdir(parents=True, exist_ok=True)
    Path(folder, rel).write_bytes(data.encode() if isinstance(data, str) else data)


def describe(p):
    if os.path.islink(p):
        return ("link", os.readlink(p))
    return ("dir",) if os.path.isdir(p) else ("file", bool(os.stat(p).st_mode & stat.S_IXUSR), Path(p).read_bytes())


def tree_of(root):
    return {os.path.relpath(os.path.join(dp, n), root): describe(os.path.join(dp, n))
            for dp, dns, fns in os.walk(root) for n in dns + fns}


def repo_state(repo):
    keep = lambda t, skip: {k: v for k, v in t.items() if k.split(os.sep)[0] != skip}
    return {"refs": repo.git("for-each-ref"), "head": repo.git("symbolic-ref", "HEAD"),
            "index": repo.git("ls-files", "-s"), "files": keep(tree_of(repo.path), ".git"),
            "gitdir": keep(tree_of(os.path.join(repo.path, ".git")), "objects")}


class Acceptance(unittest.TestCase):
    def setUp(self):
        self.repo, self.j = Repo(), Jobs()
        self.addCleanup(lambda: (self.repo.close(), self.j.close()))
        project(self.j, self.repo)
        self.repo.commit({"test_base.py": OK_TEST}, "target has its own passing test")
    def cmd(self, *args, code=0):
        c, out, err = self.j.cli(*args)
        self.assertTrue((c != 0) if code is None else c == code, f"{args} exit {c}: {out}{err}")
        return out + err
    def start(self, name):
        return next(t for t in self.cmd("start", "proj", name).split() if os.path.isdir(t))
    def sub(self, name, code=0):
        return self.cmd("submit", "proj", name, code=code)
    def save(self, name, msg):
        return self.cmd("save", "proj", name, "-m", msg)
    def undo(self, *extra):
        return self.cmd("undo", "proj", "c", *extra)
    def fill(self, name, files):
        f = self.start(name)
        for rel, data in files.items():
            put(f, rel, data)
        return self.sub(name)
    def combined(self, *changes):
        [self.fill(name, files) for name, files in changes]
        return self.combine()
    def combine(self):
        data = json.loads(self.j.cli("combine", "proj", "--json")[1])
        return data, {x["name"]: x["outcome"] for x in data["changes"]}
    def verified(self, run_id):
        return self.j.status(run_id)[1]["verified"]
    def export(self, run_id, branch):
        self.cmd("export", str(run_id), branch)
        return self.repo.git("ls-tree", "-r", "--name-only", branch).splitlines()
    def check_branch(self, name, files):
        self.repo.git("checkout", "-q", "main")
        self.repo.on(name, files)
        return self.j.check("proj", self.repo.sha(name))[1]
    def refs(self):
        return set(self.repo.git("for-each-ref", "--format=%(refname)").splitlines())
    def version_id(self, history, msg):
        return next(w for line in history.splitlines() if msg in line for w in line.split() if w.isalnum())
    def test_agents_are_isolated(self):
        f1, f2 = self.start("one"), self.start("two")
        put(f1, "a.txt", "1")
        self.assertFalse(os.path.exists(os.path.join(f2, "a.txt")))
        self.cmd("save", "proj", "one")
        put(f2, "a.txt", "2")
        self.assertEqual(Path(f1, "a.txt").read_text(), "1")
    def test_developer_repo_untouched(self):
        Path(self.repo.path, "untracked.txt").write_text("u")
        Path(self.repo.path, "README.md").write_text("dirty\n")
        before = repo_state(self.repo)
        f = self.start("c")
        put(f, "README.md", "changed\n")
        put(f, "new.txt", "n")
        self.save("c", "msg-one")
        put(f, "new.txt", "m")
        self.save("c", "msg-two")
        self.undo()
        self.sub("c")
        self.combine()
        self.assertEqual(repo_state(self.repo), before)
    def test_export_adds_exactly_one_branch(self):
        self.fill("c", {"x.txt": "x"})
        data, _ = self.combine()
        self.assertTrue(self.verified(data["run_id"]))
        before = self.refs()
        self.cmd("export", str(data["run_id"]), "ready")
        self.assertEqual((self.refs() - before, before - self.refs()), ({"refs/heads/ready"}, set()))
        self.assertEqual(self.repo.git("rev-parse", "ready^{tree}"), self.j.status(data["run_id"])[1]["tree"])
    def test_save_undo_redo_and_history(self):
        f = self.start("c")
        for n in ("one", "two", "three"):
            put(f, "a.txt", n)
            self.save("c", f"msg-{n}")
        self.undo()
        self.assertEqual(Path(f, "a.txt").read_text(), "two")
        self.undo()
        self.assertEqual(Path(f, "a.txt").read_text(), "one")
        hist = self.cmd("history", "proj", "c")
        self.assertTrue(all(f"msg-{n}" in hist for n in ("one", "two", "three")), hist)
        self.undo("--to", self.version_id(hist, "msg-three"))
        self.assertEqual(Path(f, "a.txt").read_text(), "three")
    def test_undo_refused_at_first_version(self):
        f = self.start("c")
        initial = tree_of(f)
        put(f, "a.txt", "one")
        self.save("c", "msg-one")
        after_one = tree_of(f)
        put(f, "a.txt", "two")
        self.save("c", "msg-two")
        for _ in range(5):
            before = tree_of(f)
            if self.j.cli("undo", "proj", "c")[0] != 0:
                self.assertEqual(tree_of(f), before, "a refused undo must not change files")
                break
        else:
            self.fail("undo never refused at the first version")
        self.assertIn(tree_of(f), (initial, after_one))
    def test_file_kinds_come_back_exactly(self):
        f = self.start("c")
        put(f, "keep.txt", "k")
        put(f, "gone.txt", "g")
        put(f, "old.txt", "o")
        put(f, "blob.bin", bytes(range(256)))
        put(f, "run.sh", "echo\n")
        os.chmod(Path(f, "run.sh"), 0o755)
        os.symlink("keep.txt", os.path.join(f, "link"))
        self.save("c", "msg-one")
        first = tree_of(f)
        os.remove(Path(f, "gone.txt"))
        os.rename(Path(f, "old.txt"), Path(f, "new.txt"))
        put(f, "fresh.txt", "f")
        put(f, "blob.bin", b"\x00")
        put(f, "keep.txt", "changed")
        os.chmod(Path(f, "run.sh"), 0o644)
        os.remove(os.path.join(f, "link"))
        os.symlink("missing", os.path.join(f, "link"))
        self.save("c", "msg-two")
        self.undo()
        self.assertEqual(tree_of(f), first)
    def test_ignored_files_left_alone(self):
        self.repo.commit({".gitignore": "*.log\n"}, "ignore logs")
        f = self.start("c")
        put(f, "a.txt", "one")
        self.save("c", "msg-one")
        put(f, "a.txt", "two")
        self.save("c", "msg-two")
        put(f, "debug.log", "keep")
        self.undo()
        self.assertEqual((Path(f, "a.txt").read_text(), Path(f, "debug.log").read_text()), ("one", "keep"))
    def test_independent_changes_all_included(self):
        data, out = self.combined(("a", {"a.txt": "a"}), ("b", {"b.txt": "b"}))
        self.assertEqual(out, {"a": "included", "b": "included"})
        self.assertTrue(self.verified(data["run_id"]))
        self.assertTrue({"a.txt", "b.txt"} <= set(self.export(data["run_id"], "run-both")))
    def test_textual_conflict_sets_aside_later_only(self):
        data, out = self.combined(("a", {"README.md": "alpha\n"}), ("b", {"README.md": "beta\n"}))
        self.assertEqual(out, {"a": "included", "b": "conflict"})
        self.assertTrue(self.verified(data["run_id"]))
    def test_failing_change_set_aside(self):
        data, out = self.combined(("a", {"a.txt": "a"}), ("b", {"test_bad.py": FAIL_TEST}))
        self.assertEqual(out, {"a": "included", "b": "failed"})
        self.assertTrue(self.verified(data["run_id"]))
    def test_pair_failing_together_includes_one(self):
        self.repo.commit({"test_total.py": TOTAL}, "add total test")
        data, out = self.combined(("a", {"slot_a.txt": "a"}), ("b", {"slot_b.txt": "b"}))
        self.assertEqual(sorted(out.values()), ["failed", "included"])
        self.assertTrue(self.verified(data["run_id"]))
    def test_same_place_python_functions_both_included(self):
        base = "def base():\n    return 1\n"
        self.repo.commit({"calc.py": base}, "add calc")
        changes = [(n, {"calc.py": base + f"\n\ndef {n}_fn():\n    return {v}\n", f"test_{n}.py": UNITTEST.format(n, v)})
                   for n, v in (("a", 2), ("b", 3))]
        data, out = self.combined(*changes)
        self.assertEqual(out, {"a": "included", "b": "included"})
        self.assertTrue(self.verified(data["run_id"]))
        self.export(data["run_id"], "run-calc")
        src = self.repo.git("show", "run-calc:calc.py")
        for fn in ("base", "a_fn", "b_fn"):
            self.assertEqual(src.count(f"def {fn}("), 1, src)
    def test_nothing_submitted_exits_1(self):
        self.start("a")
        self.cmd("combine", "proj", code=1)
    def test_submit_warns_about_removed_function_in_use(self):
        self.repo.commit({"lib.py": "def greet():\n    return 'hi'\n"}, "add lib")
        self.fill("a", {"lib.py": "def hello():\n    return 'hi'\n"})
        self.assertIn("greet", self.fill("b", {"app.py": "from lib import greet\n\ndef main():\n    return greet()\n"}))
    def test_edits_after_submit_wait_for_resubmit(self):
        f = self.start("a")
        put(f, "a.txt", "a")
        self.sub("a")
        put(f, "late.txt", "l")
        data, _ = self.combine()
        files = self.export(data["run_id"], "run-first")
        self.assertTrue("a.txt" in files and "late.txt" not in files)
        self.sub("a")
        data, _ = self.combine()
        self.assertIn("late.txt", self.export(data["run_id"], "run-second"))
    def test_update_conflict_then_resolve(self):
        self.fill("a", {"README.md": "alpha\n"})
        b = self.start("b")
        put(b, "README.md", "beta\n")
        self.cmd("update", "proj", "b", "--with", "a", code=1)
        self.assertIn("<<<<<<<", Path(b, "README.md").read_text())
        self.sub("b", code=None)
        put(b, "README.md", "resolved\n")
        self.sub("b")
        data, out = self.combine()
        self.assertEqual((out["b"], self.verified(data["run_id"])), ("included", True))
    def test_failing_target_exits_2(self):
        self.repo.commit({"test_main.py": FAIL_TEST}, "broken main")
        self.fill("a", {"a.txt": "a"})
        self.assertIn("main", self.cmd("combine", "proj", code=2).lower())
    def test_export_refusals(self):
        bad = self.check_branch("bad", {"test_bad.py": FAIL_TEST})
        self.assertFalse(bad["verified"])
        self.cmd("export", str(bad["run_id"]), "shipit", code=None)
        good = self.check_branch("good", {"g.txt": "g"})
        self.assertTrue(good["verified"])
        self.repo.git("checkout", "-q", "main")
        self.repo.commit({"m.txt": "m"}, "move main")
        self.assertTrue(self.j.status(good["run_id"])[1]["stale"])
        self.cmd("export", str(good["run_id"]), "shipit", code=None)
        taken = self.check_branch("taken", {"t.txt": "t"})
        self.repo.git("checkout", "-q", "main")
        before = (self.repo.sha("main"), self.repo.sha("taken"))
        self.cmd("export", str(taken["run_id"]), "main", code=None)
        self.cmd("export", str(taken["run_id"]), "taken", code=None)
        self.assertEqual((self.repo.sha("main"), self.repo.sha("taken")), before)
        self.assertNotIn("refs/heads/shipit", self.refs())
    def test_merged_export_leaves_nothing_to_combine(self):
        self.fill("a", {"a.txt": "a"})
        data, _ = self.combine()
        self.export(data["run_id"], "ready")
        self.repo.git("checkout", "-q", "main")
        self.repo.git("merge", "--no-ff", "-q", "-m", "merge ready", "ready")
        self.assertNotIn("included", self.combine()[1].values())
    def test_drop_removes_folder_and_name_is_reusable(self):
        f = self.start("d")
        self.cmd("drop", "proj", "d")
        self.assertFalse(os.path.exists(f))
        self.assertTrue(os.path.isdir(self.start("d")))
