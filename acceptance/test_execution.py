"""Execution acceptance cases for Jobs: J-01, J-02, J-12 to J-19, J-22. Black box: CLI only."""
import json, os, re, shutil, socket, subprocess, sys, time, unittest, uuid
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from support import FAIL_TEST, JOBS_DIR, OK_TEST, PROGRAM, UNIT, Jobs, Repo, project
SANDBOX_BODY = '''import glob, os, socket, unittest


class SandboxTests(unittest.TestCase):
    def test_no_internet(self):
        with self.assertRaises(OSError):
            socket.create_connection(("1.1.1.1", 443), timeout=3)
    def test_no_host_loopback(self):
        with self.assertRaises(OSError):
            socket.create_connection(("127.0.0.1", HOST_PORT), timeout=3)
    def test_no_home_or_jobs_home(self):
        self.assertFalse(os.path.exists(REAL_HOME))
        self.assertFalse(os.path.exists(os.path.join(REAL_HOME, ".ssh")))
        self.assertFalse(os.path.exists(JOBS_HOME))
    def test_no_secret_anywhere(self):
        self.assertNotIn("FAKE_TOKEN", os.environ)
        self.assertFalse(any(SECRET in v for v in os.environ.values()))
        for path in glob.glob("/proc/[0-9]*/environ"):
            try:
                data = open(path, "rb").read()
            except OSError:
                continue
            self.assertNotIn(SECRET.encode(), data, path)
            self.assertNotIn(b"FAKE_TOKEN=", data, path)
            names = {entry.split(b"=")[0].decode() for entry in data.split(b"\\0") if entry}
            self.assertLessEqual(names, {"PATH", "HOME", "LANG", "PWD", "OLDPWD"}, path)
    def test_usr_is_read_only(self):
        with self.assertRaises(OSError):
            open("/usr/jobs_qa_probe", "w")
'''
ABORT = "import os, unittest\n\nclass AbortTests(unittest.TestCase):\n    def test_abort(self):\n        os.abort()\n"
FLOOD = ("import unittest\n\nclass FloodTests(unittest.TestCase):\n    def test_flood(self):\n"
         "        while True:\n            print('x' * 4096)\n")
SLOW = "import time, unittest\n\nclass SlowTests(unittest.TestCase):\n    def test_slow(self):\n        time.sleep(30)\n"
REAL = "import unittest\n\nclass RealTests(unittest.TestCase):\n    def test_real(self):\n        self.assertEqual(1, 2)\n"
GUTTED = "import unittest\n\nclass RealTests(unittest.TestCase):\n    def test_real(self):\n        pass\n"
REQ_KEEP = ("import unittest\n\nclass ReqTests(unittest.TestCase):\n    def test_must(self):\n        pass\n\n"
            "    def test_other(self):\n        pass\n")
REQ_DROP = "import unittest\n\nclass ReqTests(unittest.TestCase):\n    def test_other(self):\n        pass\n"
SKIP_ONLY = ("import unittest\n\nclass SkipTests(unittest.TestCase):\n    @unittest.skip('qa')\n"
             "    def test_later(self):\n        pass\n")
SKIP_AND_OK = SKIP_ONLY + "\n    def test_ok(self):\n        self.assertEqual(1, 1)\n"
PYTHON_CHECK = lambda pattern: {"name": pattern.split("*")[0], "command": ["python3", "/jobs/unittest_junit.py", pattern]}


def no_survivors(marker, wait=5.0):
    end = time.time() + wait
    while subprocess.run(["pgrep", "-f", marker], capture_output=True).returncode == 0:
        if time.time() > end:
            return False
        time.sleep(0.2)
    return True


def run_ids(j, name="proj"):
    out = j.cli("runs", name)[1]
    try:
        return [int(row["run_id"]) for row in json.loads(out)]
    except ValueError:
        return [int(n) for n in re.findall(r"(?m)^\s*(\d+)\b", out)]


class ExecutionCases(unittest.TestCase):
    def setUp(self):
        self.r, self.j = Repo(), Jobs()
        self.addCleanup(self.r.close)
        self.addCleanup(self.j.close)
    def test_j01_no_checks_never_verified(self):
        feat = self.r.on("feat", {"test_ok.py": OK_TEST})
        project(self.j, self.r, checks=[])
        code, d, _ = self.j.check("proj", feat)
        self.assertEqual((code, d["state"], d["verified"], d["checks"]), (1, "blocked", False, []))
        self.assertNotEqual(d["reason"], "")
    def test_j02_missing_command_inconclusive(self):
        feat = self.r.on("feat", {"x.txt": "x\n"})
        project(self.j, self.r, checks=[{"name": "unit", "command": ["qa-no-such-tool-7f3a"]}])
        code, d, _ = self.j.check("proj", feat)
        self.assertEqual((code, d["state"], d["verified"]), (1, "finished", False))
        self.assertEqual(d["checks"][0]["outcome"], "inconclusive")
    def test_j12_sandbox_isolation(self):
        secret = "qa-fake-secret-42"
        listener = socket.create_server(("127.0.0.1", 0))
        self.addCleanup(listener.close)
        port = listener.getsockname()[1]
        socket.create_connection(("127.0.0.1", port), timeout=3).close()  # reachable from the host
        head = f"HOST_PORT = {port}\nREAL_HOME = {os.path.expanduser('~')!r}\nJOBS_HOME = {self.j.home!r}\nSECRET = {secret!r}\n"
        feat = self.r.on("sbx", {"test_sandbox.py": head + SANDBOX_BODY})
        project(self.j, self.r)
        code, d, _ = self.j.check("proj", feat, env={"FAKE_TOKEN": secret})
        self.assertEqual((code, d["verified"]), (0, True), d)
        self.assertEqual([c["outcome"] for c in d["checks"]], ["pass"])
    def test_j13_no_bubblewrap_means_no_run(self):
        bindir = os.path.join(self.j.scratch, "bin")
        os.makedirs(bindir)
        for tool in ("git", "python3", "systemd-run", "systemctl"):
            if shutil.which(tool):
                os.symlink(os.path.realpath(shutil.which(tool)), os.path.join(bindir, tool))
        self.assertIsNone(shutil.which("bwrap", path=bindir))
        marker = os.path.join(self.j.scratch, "ran.marker")
        feat = self.r.on("feat", {"test_ok.py": OK_TEST})
        project(self.j, self.r, checks=[{"name": "unit", "command": [
            "python3", "-c", "import pathlib, sys; pathlib.Path(sys.argv[1]).touch()", marker]}])
        code, out, _ = self.j.cli("check", "proj", feat, "--target", "main", "--json", path=bindir)
        self.assertNotEqual(code, 0)
        self.assertFalse(os.path.exists(marker), "the check command ran without a sandbox")
        try:
            d = json.loads(out)
        except ValueError:
            return  # no JSON is acceptable: nothing was verified
        self.assertFalse(d["verified"])
        self.assertTrue(all(c["outcome"] == "inconclusive" for c in d["checks"]))
    def breach(self, command, **limits):
        bad = self.r.on("bad", {"x.txt": "x\n"})
        good = self.r.on("good", {"test_ok.py": OK_TEST})
        marker = "qa-mark-" + uuid.uuid4().hex
        project(self.j, self.r, name="bad", checks=[dict(name="unit", command=command(marker), **limits)])
        code, d, _ = self.j.check("bad", bad)
        self.assertEqual((code, d["verified"]), (1, False))
        self.assertEqual([c["outcome"] for c in d["checks"]], ["inconclusive"])
        self.assertTrue(no_survivors(marker), "a process from the breached check survived")
        project(self.j, self.r, name="good")
        code, d, _ = self.j.check("good", good)
        self.assertEqual((code, d["verified"]), (0, True))
    def test_j14_timeout_breach(self):
        self.breach(lambda m: ["python3", "-c", "import sys, time; time.sleep(600)", m], timeout_seconds=3)
    def test_j14_memory_breach(self):
        self.breach(lambda m: ["python3", "-c", "import sys, time\n"
                               "b = [bytearray(10 * 1024 * 1024) for _ in range(100)]\ntime.sleep(30)", m],
                    memory_mb=64, timeout_seconds=20)
    def test_j14_process_limit_breach(self):
        self.breach(lambda m: ["python3", "-c", "import subprocess, sys, time\n"
                               "ps = [subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(600)',"
                               " sys.argv[1]]) for _ in range(30)]\ntime.sleep(30)", m],
                    processes=4, timeout_seconds=20)
    def test_j15_abort_inconclusive_assertion_fails(self):
        self.r.on("abort", {"test_abort.py": ABORT})
        self.r.on("failing", {"test_fail.py": FAIL_TEST})
        project(self.j, self.r)
        code, d, _ = self.j.check("proj", self.r.sha("abort"))
        self.assertEqual((code, d["verified"], d["checks"][0]["outcome"]), (1, False, "inconclusive"))
        code, d, _ = self.j.check("proj", self.r.sha("failing"))
        self.assertEqual((code, d["verified"], d["checks"][0]["outcome"]), (1, False, "fail"))
    def test_j16_zero_and_skipped_tests(self):
        self.r.on("zero", {"test_zero.py": "import unittest\n"})
        self.r.on("skip", {"test_skip.py": SKIP_ONLY})
        mix = self.r.on("mix", {"test_mix.py": SKIP_AND_OK})
        project(self.j, self.r)
        project(self.j, self.r, name="allow", checks=[dict(UNIT, allow_skips=True)])
        for branch in ("zero", "skip"):
            code, d, _ = self.j.check("proj", self.r.sha(branch))
            self.assertEqual((code, d["verified"], d["checks"][0]["outcome"]), (1, False, "inconclusive"))
        code, d, _ = self.j.check("allow", mix)
        self.assertEqual((code, d["verified"], d["checks"][0]["outcome"]), (0, True, "pass"))
    def test_j17_trusted_copy_wins_and_required_test_missing(self):
        guts = self.r.on("guts", {"test_real.py": GUTTED})
        project(self.j, self.r, name="trust", trusted={"test_real.py": REAL})
        code, d, _ = self.j.check("trust", guts)
        self.assertEqual((code, d["verified"], d["checks"][0]["outcome"]), (1, False, "fail"))

        keep = self.r.on("keep", {"test_req.py": REQ_KEEP})
        drop = self.r.on("drop", {"test_req.py": REQ_DROP})
        project(self.j, self.r, name="req", checks=[dict(UNIT, required_tests=["test_req.ReqTests.test_must"])])
        code, d, _ = self.j.check("req", keep)
        self.assertEqual((code, d["verified"]), (0, True))  # control: the required test is present and passes
        code, d, _ = self.j.check("req", drop)
        self.assertEqual((code, d["verified"], d["checks"][0]["outcome"]), (1, False, "inconclusive"))
    def test_j18_one_pass_one_fail_not_verified(self):
        mixed = self.r.on("mixed", {"test_good.py": OK_TEST, "test_bad.py": FAIL_TEST})
        project(self.j, self.r, checks=[PYTHON_CHECK("test_good*.py"), PYTHON_CHECK("test_bad*.py")])
        code, d, _ = self.j.check("proj", mixed)
        self.assertEqual((code, d["verified"]), (1, False))
        self.assertEqual({c["name"]: c["outcome"] for c in d["checks"]}, {"test_good": "pass", "test_bad": "fail"})
    def test_j19_killed_jobs_leaves_no_running_run(self):
        slow = self.r.on("slow", {"test_slow.py": SLOW})
        good = self.r.on("good", {"test_ok.py": OK_TEST})
        project(self.j, self.r)
        p = subprocess.Popen([PROGRAM, "check", "proj", slow, "--target", "main", "--json"],
                             cwd=JOBS_DIR, env=self.j.env(), stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        time.sleep(2)
        p.kill()
        p.wait(timeout=10)
        ids = run_ids(self.j)
        self.assertTrue(ids, "the killed check left no run to inspect")
        code, s, _ = self.j.status(max(ids))
        self.assertEqual((code, s["verified"]), (1, False))
        self.assertNotEqual(s["state"], "running")
        self.assertNotEqual(s["reason"], "")
        code, d, _ = self.j.check("proj", good)
        self.assertEqual((code, d["verified"]), (0, True))
    def test_j22_output_flood_inconclusive_small_log(self):
        flood = self.r.on("flood", {"test_flood.py": FLOOD})
        project(self.j, self.r, checks=[dict(UNIT, timeout_seconds=5)])
        code, d, _ = self.j.check("proj", flood)
        self.assertEqual((code, d["verified"], d["checks"][0]["outcome"]), (1, False, "inconclusive"))
        log = d["checks"][0]["log"]
        path = log if os.path.isabs(log) else os.path.join(self.j.home, log)
        self.assertTrue(os.path.exists(path), path)
        self.assertLess(os.path.getsize(path), 100 * 1024 * 1024)
