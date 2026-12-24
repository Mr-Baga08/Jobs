import base64, http.client, json, os, re, shutil, socket, subprocess, tempfile, urllib.error, urllib.parse, urllib.request
from pathlib import Path

JOBS_DIR = str(Path(__file__).resolve().parent.parent)
PROGRAM = os.environ.get("JOBS_PROGRAM", JOBS_DIR + "/bin/jobs")
UNIT = {"name": "unit", "command": ["python3", "/jobs/unittest_junit.py", "test_*.py"]}
OK_TEST = "import unittest\n\nclass OkTests(unittest.TestCase):\n    def test_ok(self):\n        self.assertEqual(1 + 1, 2)\n"
FAIL_TEST = "import unittest\n\nclass FailTests(unittest.TestCase):\n    def test_fail(self):\n        self.assertEqual(1, 2)\n"
HEX = re.compile(r"^([0-9a-f]{40}|[0-9a-f]{64})$")
FIELDS = {"run_id": int, "project": str, "target": str, "base": str, "head": str, "state": str, "reason": str,
          "conflicts": list, "checks": list, "stale": list, "superseded": bool, "verified": bool}


def check_shape(d):
    for k, t in FIELDS.items():
        assert isinstance(d.get(k), t), f"{k} missing or wrong type: {d.get(k)!r}"
    assert "tree" in d and (d["tree"] is None or HEX.match(d["tree"])), "tree must be a full ID or null"
    assert HEX.match(d["base"]) and HEX.match(d["head"]), "base and head must be full IDs"
    assert d["state"] in ("running", "finished", "conflict", "blocked"), d["state"]
    assert d["reason"] or d["state"] != "blocked", "a blocked run must say why"
    assert not (d["reason"] and d["verified"]), "a verified run has nothing to explain"
    assert bool(d["conflicts"]) == (d["state"] == "conflict"), "conflicts only for conflict runs"
    for c in d["checks"]:
        assert {"name", "outcome", "reason", "seconds", "log"} <= set(c), c
        assert c["outcome"] in ("pass", "fail", "inconclusive"), c
    rule = d["state"] == "finished" and not d["stale"] and not d["superseded"] and all(c["outcome"] == "pass" for c in d["checks"]) and bool(d["checks"])
    assert d["verified"] == rule, "verified disagrees with the contract rule"


class Repo:
    def __init__(self):
        self.path = tempfile.mkdtemp(prefix="qa-repo-")
        self.git("init", "-q", "-b", "main")
        for k, v in [("user.name", "QA"), ("user.email", "qa@example.test"), ("commit.gpgsign", "false")]:
            self.git("config", k, v)
        self.commit({"README.md": "base\n"}, "base")
    def git(self, *args):
        r = subprocess.run(["git", "-C", self.path, *args], capture_output=True, text=True)
        assert r.returncode == 0, f"git {args} failed: {r.stderr}"
        return r.stdout.strip()
    def commit(self, files, msg="change"):
        for rel, text in files.items():
            Path(self.path, rel).parent.mkdir(parents=True, exist_ok=True)
            Path(self.path, rel).write_text(text)
        self.git("add", "-A")
        self.git("commit", "-q", "-m", msg)
        return self.sha("HEAD")
    def on(self, branch, files, start="main"):
        """Commit files on branch (created from start if new). Returns the commit ID."""
        if subprocess.run(["git", "-C", self.path, "rev-parse", "--verify", "-q", branch]).returncode:
            self.git("checkout", "-q", "-b", branch, start)
        else:
            self.git("checkout", "-q", branch)
        return self.commit(files, f"{branch} change")
    def sha(self, ref):
        return self.git("rev-parse", ref)
    def advance(self, branch, to):
        self.git("checkout", "-q", branch)
        self.git("merge", "--ff-only", "-q", to)
    def close(self): shutil.rmtree(self.path, ignore_errors=True)


class Jobs:
    def __init__(self):
        self.scratch = tempfile.mkdtemp(prefix="qa-scratch-")
        self.home = os.path.join(self.scratch, "jobs-home")
        os.makedirs(self.home)
    def env(self, extra=None):
        return dict(os.environ, JOBS_HOME=self.home, **(extra or {}))
    def cli(self, *args, path=None, env=None):
        e = self.env(env)
        e.update(PATH=path) if path else None
        r = subprocess.run([PROGRAM, *args], cwd=JOBS_DIR, env=e,
                           capture_output=True, text=True, timeout=900)
        return r.returncode, r.stdout, r.stderr
    def _json(self, args, **kw):
        code, out, err = self.cli(*args, "--json", **kw)
        if not out.startswith("{"):
            return code, None, err
        data = json.loads(out)
        check_shape(data)
        assert code == (0 if data["verified"] else 1), f"exit {code} but verified={data['verified']}"
        return code, data, err
    def check(self, name, commit, rerun=False, **kw):
        args = ["check", name, commit, "--target", "main"] + (["--rerun"] if rerun else [])
        return self._json(args, **kw)
    def status(self, run_id, **kw):
        return self._json(["status", str(run_id)], **kw)
    def close(self): shutil.rmtree(self.scratch, ignore_errors=True)


def project(j, repo, name="proj", checks=None, trusted=None, settings=None):
    checks = [UNIT] if checks is None else checks
    lines = ['trusted_dir = "trusted"'] if trusted else []
    lines += [f"{k} = {json.dumps(v)}" for k, v in ({"test_after_submit": False} | (settings or {})).items()]
    for rel, text in (trusted or {}).items():
        Path(j.scratch, "trusted", rel).parent.mkdir(parents=True, exist_ok=True)
        Path(j.scratch, "trusted", rel).write_text(text)
    for c in checks:
        lines += ["[[checks]]"] + [f"{k} = {json.dumps(v)}" for k, v in c.items()]
    path = os.path.join(j.scratch, name + ".toml")
    Path(path).write_text("\n".join(lines) + "\n")
    code, _, err = j.cli("register", name, repo.path, "--policy", path)
    assert code == 0, f"register failed: {err}"
    return path


class PageServer:
    """Starts `jobs setup` for a test and fetches its pages. The test needs self.jobs, which it makes before calling prepare."""
    def prepare(self):
        self.home = Path(self.jobs.scratch, "home")  # never the real ~/.ssh
        self.home.mkdir()
        with socket.socket() as free:
            free.bind(("127.0.0.1", 0))
            self.port = free.getsockname()[1]
    def start(self, env, *options):
        self.server = subprocess.Popen([PROGRAM, "setup", "--port", str(self.port), *options], env=self.jobs.env({"HOME": str(self.home), **env}),
                                       stdout=subprocess.PIPE, text=True)
        self.addCleanup(self.server.stdout.close)
        self.addCleanup(self.server.wait)
        self.addCleanup(self.server.kill)
        for line in self.server.stdout:
            if found := re.search(r"http://\S+/", line):
                self.address = found.group()
                break
    def get(self, address=None, form=None, host=None):
        data = urllib.parse.urlencode(form).encode() if form is not None else None
        request = urllib.request.Request(address or self.address, data, {"Host": host} if host else {})
        try:
            with urllib.request.urlopen(request, timeout=20) as reply:
                return reply.status, reply.read().decode(errors="replace")
        except urllib.error.HTTPError as refusal:
            with refusal:
                return refusal.code, refusal.read().decode(errors="replace")
    def open_to(self, visitor):
        self.server.kill()
        self.start({}, "--listen", "127.0.0.2", "--for", visitor)
        self.password = Path(self.jobs.home, "page-password").read_text().strip()
    def visit(self, path="/", password=None, form=None, origin=None, host=None, sender="127.0.0.1"):
        connection = http.client.HTTPConnection("127.0.0.2", self.port, timeout=10, source_address=(sender, 0))
        headers = {"Host": host or f"127.0.0.2:{self.port}"}
        if password is not None:
            headers["Authorization"] = "Basic " + base64.b64encode(f"jobs:{password}".encode()).decode()
        if origin:
            headers["Origin"] = origin
        try:
            connection.request("POST" if form else "GET", path, urllib.parse.urlencode(form) if form else None, headers)
            reply = connection.getresponse()
            return reply.status, reply.read().decode(errors="replace")
        except OSError:
            return 0, ""
        finally:
            connection.close()
