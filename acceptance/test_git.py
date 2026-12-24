"""Git acceptance cases for Jobs: J-03 to J-11 and J-20. Black box: only the CLI and Git are used."""
import json, os, subprocess, sys, unittest
from pathlib import Path
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from support import FAIL_TEST, HEX, OK_TEST, UNIT, Jobs, Repo, project
LIB_OLD = ("import unittest\nimport lib\n\nclass LibTests(unittest.TestCase):\n"
           "    def test_compute(self):\n        self.assertEqual(lib.compute(), 1)\n")
APP_TEST = ("import unittest\nimport app\n\nclass AppTests(unittest.TestCase):\n"
            "    def test_run(self):\n        self.assertEqual(app.run(), 1)\n")


def snapshot(path):
    git = lambda *a: subprocess.run(["git", "-C", path, *a], capture_output=True, text=True).stdout
    # --no-optional-locks stops status rewriting the index
    snap = {"status": git("--no-optional-locks", "status", "--porcelain", "--untracked-files=all"),
            "index": Path(path, ".git", "index").read_bytes(), "refs": git("for-each-ref")}
    for root, dirs, files in os.walk(path):
        dirs[:] = [d for d in dirs if d != ".git"]
        snap.update({os.path.join(root, f): Path(root, f).read_bytes() for f in files})
    return snap


class GitCases(unittest.TestCase):
    def setUp(self):
        self.r, self.j = Repo(), Jobs()
        self.addCleanup(self.r.close)
        self.addCleanup(self.j.close)
    def test_j03_same_line_conflict(self):
        self.r.commit({"a.txt": "one\ntwo\nthree\n"}, "base")
        feat = self.r.on("feature", {"a.txt": "one\nFEATURE\nthree\n"})
        self.r.on("main", {"a.txt": "one\nMAIN\nthree\n"})
        project(self.j, self.r)
        code, d, _ = self.j.check("proj", feat)
        self.assertEqual((code, d["state"], d["verified"]), (1, "conflict", False))
        self.assertIn("a.txt", d["conflicts"])
        self.assertEqual((d["checks"], d["tree"], d["reason"]), ([], None, ""))
    def test_j04_rename_plus_new_caller_fails_combined(self):
        r = self.r
        r.commit({"lib.py": "def compute():\n    return 1\n", "test_lib.py": LIB_OLD}, "base")
        ren = r.on("rename", {"lib.py": "def compute_value():\n    return 1\n",
                              "test_lib.py": LIB_OLD.replace("lib.compute()", "lib.compute_value()")})
        call = r.on("caller", {"app.py": "from lib import compute\n\ndef run():\n    return compute()\n",
                               "test_app.py": APP_TEST})
        project(self.j, r)
        for commit in (ren, call):  # main is still the base, so each branch runs against its own base
            code, d, _ = self.j.check("proj", commit)
            self.assertEqual((code, d["verified"]), (0, True), d)
        r.advance("main", "rename")
        code, d, _ = self.j.check("proj", call)
        self.assertEqual((code, d["state"], d["verified"]), (1, "finished", False))
        self.assertRegex(d["tree"] or "", HEX)
        self.assertEqual([c["outcome"] for c in d["checks"]], ["fail"])
        self.assertEqual(d["base"], r.sha("main"))
    def test_j05_unrelated_history_blocked_and_unknown_commit(self):
        r = self.r
        r.git("checkout", "-q", "--orphan", "island")
        r.git("rm", "-rf", "-q", ".")
        island = r.commit({"island.txt": "x\n"}, "island")
        project(self.j, r)
        code, d, _ = self.j.check("proj", island)
        self.assertEqual((code, d["state"], d["verified"], d["tree"], d["checks"]), (1, "blocked", False, None, []))
        self.assertNotEqual(d["reason"], "")
        code, out, err = self.j.cli("check", "proj", "0123456789abcdef0123456789abcdef01234567",
                                    "--target", "main", "--json")
        self.assertIn(code, (1, 2))  # not verified either way
        if code == 1:
            d = json.loads(out)
            self.assertEqual((d["state"], d["verified"]), ("blocked", False))
        else:
            self.assertTrue(err.strip(), "exit 2 must explain itself on stderr")
    def test_j05b_export_ignore_cannot_hide_failing_test(self):
        head = self.r.on("hidden", {".gitattributes": "test_*.py export-ignore\n", "test_bad.py": FAIL_TEST})
        project(self.j, self.r)
        code, d, _ = self.j.check("proj", head)
        self.assertEqual((code, d["verified"]), (1, False))
        self.assertEqual([c["outcome"] for c in d["checks"]], ["fail"])
    def test_j06_target_moves_makes_run_stale_then_new_run(self):
        feat = self.r.on("feat", {"test_ok.py": OK_TEST})
        project(self.j, self.r)
        code, d1, _ = self.j.check("proj", feat)
        self.assertEqual((code, d1["verified"]), (0, True))
        self.r.on("main", {"NOTES.txt": "later\n"})
        code, s, _ = self.j.status(d1["run_id"])
        self.assertEqual((code, s["verified"]), (1, False))
        self.assertTrue(s["stale"])
        self.assertEqual(s["base"], d1["base"])
        code, d2, _ = self.j.check("proj", feat)
        self.assertNotEqual(d2["run_id"], d1["run_id"])
        self.assertEqual((code, d2["verified"], d2["stale"]), (0, True, []))
    def test_j07_policy_edit_and_trusted_edit_make_run_stale(self):
        feat = self.r.on("feat", {"test_ok.py": OK_TEST})
        policy = project(self.j, self.r, checks=[dict(UNIT, timeout_seconds=60)])
        _, d, _ = self.j.check("proj", feat)
        self.assertTrue(d["verified"])
        Path(policy).write_text(Path(policy).read_text().replace("timeout_seconds = 60", "timeout_seconds = 61"))
        code, s, _ = self.j.status(d["run_id"])
        self.assertEqual((code, s["verified"]), (1, False))
        self.assertTrue(s["stale"], "policy edit must make the pass stale")

        project(self.j, self.r, name="t", trusted={"settings.txt": "fixed\n"})
        _, d, _ = self.j.check("t", feat)
        self.assertTrue(d["verified"])
        Path(self.j.scratch, "trusted", "settings.txt").write_text("changed\n")
        code, s, _ = self.j.status(d["run_id"])
        self.assertEqual((code, s["verified"]), (1, False))
        self.assertTrue(s["stale"], "trusted file edit must make the pass stale")
    def test_j09_same_inputs_same_run_then_rerun_supersedes(self):
        feat = self.r.on("feat", {"test_ok.py": OK_TEST})
        project(self.j, self.r)
        _, d1, _ = self.j.check("proj", feat)
        _, d2, _ = self.j.check("proj", feat)
        self.assertEqual(d2["run_id"], d1["run_id"])
        code, d3, _ = self.j.check("proj", feat, rerun=True)
        self.assertNotEqual(d3["run_id"], d1["run_id"])
        self.assertEqual((code, d3["verified"], d3["superseded"]), (0, True, False))
        code, old, _ = self.j.status(d1["run_id"])
        self.assertEqual((code, old["superseded"], old["verified"]), (1, True, False))
    def test_j11_dirty_developer_checkout_untouched(self):
        r = self.r
        r.commit({"a.txt": "a\n"}, "a")
        feat = r.on("feat", {"feat.txt": "feature\n", "test_ok.py": OK_TEST})
        r.git("checkout", "-q", "main")
        project(self.j, r)
        Path(r.path, "a.txt").write_text("staged\n")
        r.git("add", "a.txt")                               # staged change
        Path(r.path, "README.md").write_text("unstaged\n")  # unstaged change
        Path(r.path, "u.txt").write_text("untracked\n")     # untracked file
        before = snapshot(r.path)
        for line in ("M  a.txt", " M README.md", "?? u.txt"):
            self.assertIn(line, before["status"], "the dirty state was not set up")
        code, d, _ = self.j.check("proj", feat)
        self.assertEqual((code, d["verified"]), (0, True), d)
        self.assertEqual(snapshot(r.path), before)
    def test_j20_positive_control_verified(self):
        feat = self.r.on("feat", {"test_ok.py": OK_TEST})
        project(self.j, self.r)
        code, d, _ = self.j.check("proj", feat)
        self.assertEqual((code, d["verified"], d["state"], d["stale"], d["superseded"]),
                         (0, True, "finished", [], False))
        self.assertEqual([c["outcome"] for c in d["checks"]], ["pass"])
        self.assertEqual((d["project"], d["target"], d["head"]), ("proj", "main", feat))
        self.assertEqual(d["base"], self.r.sha("main"))
