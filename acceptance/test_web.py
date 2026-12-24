"""Several people on one Jobs over HTTP with tokens. The small web server here stands in for nginx."""
import base64, os, subprocess, threading, unittest, urllib.error, urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from support import FAIL_TEST, OK_TEST, PROGRAM, Jobs, Repo, project


class Bridge(BaseHTTPRequestHandler):
    """Starts `jobs web` for each request, as fcgiwrap does."""
    def answer(self):
        path, _, query = self.path.partition("?")
        env = self.server.env | {"REQUEST_METHOD": self.command, "PATH_INFO": path, "QUERY_STRING": query,
                                 "CONTENT_TYPE": self.headers.get("Content-Type", ""), "CONTENT_LENGTH": self.headers.get("Content-Length", "")}
        env |= {"HTTP_" + name.upper().replace("-", "_"): value for name, value in self.headers.items()}
        body = self.rfile.read(int(env["CONTENT_LENGTH"] or 0))
        done = subprocess.run([PROGRAM, "web"], env=env, input=body, capture_output=True)
        head, _, text = done.stdout.partition(b"\r\n\r\n")
        headers = [line.split(": ", 1) for line in head.decode().split("\r\n") if ": " in line]
        self.send_response_only(int(dict(headers).get("Status", "200" if headers else "500").split()[0]))
        for name, value in headers:
            self.send_header(name, value)
        self.end_headers()
        self.wfile.write(text)
    do_GET = do_POST = do_PUT = answer
    def log_message(self, *_): pass


class WebTests(unittest.TestCase):
    def setUp(self):
        self.repo, self.jobs = Repo(), Jobs()
        self.addCleanup(self.repo.close)
        self.addCleanup(self.jobs.close)
        self.repo.commit({"test_a.py": OK_TEST, "a.txt": "one\n"})
        project(self.jobs, self.repo, "shop")
        self.home = Path(self.jobs.scratch, "home")  # never the real ~/.ssh
        self.home.mkdir()
        self.server = ThreadingHTTPServer(("127.0.0.1", 0), Bridge)
        self.server.env = self.jobs.env({"HOME": str(self.home)})
        threading.Thread(target=self.server.serve_forever, daemon=True).start()
        self.addCleanup(self.server.server_close)
        self.addCleanup(self.server.shutdown)
        self.root = f"http://127.0.0.1:{self.server.server_port}"
        self.tokens = {name: self.admin("token", name)[1].strip() for name in ("ana", "ben")}
        for name in self.tokens:
            self.assertEqual(self.admin("grant", name, "shop")[0], 0)

    def admin(self, *args):
        return self.jobs.cli(*args, env={"HOME": str(self.home)})
    def ask(self, path, sign_in=None, data=None, headers={}):
        if sign_in is not None:
            headers = headers | {"Authorization": "Basic " + base64.b64encode(sign_in.encode()).decode()}
        try:
            with urllib.request.urlopen(urllib.request.Request(self.root + path, data, headers), timeout=120) as reply:
                return reply.status, reply.read().decode()
        except urllib.error.HTTPError as refusal:
            with refusal:
                return refusal.code, refusal.read().decode()
    def run_as(self, person, command, **headers):
        return self.ask("/run", f"{person}:{self.tokens[person]}", command.encode(), headers)
    def git(self, person, *args):
        folder = Path(self.home, "work-" + person)
        env = dict(os.environ, GIT_CONFIG_GLOBAL="/dev/null", GIT_TERMINAL_PROMPT="0")
        helper = f"!f() {{ echo username={person}; echo password={self.tokens[person]}; }}; f"
        done = subprocess.run(["git", "-c", f"user.name={person}", "-c", "user.email=x@example.test", "-c", f"credential.helper={helper}", *args],
                              cwd=folder if folder.exists() else self.home, env=env, capture_output=True, text=True)
        return done.returncode, done.stdout + done.stderr
    def work(self, person, change, files):
        if not Path(self.home, "work-" + person).exists():
            code, said = self.git(person, "clone", "-q", self.root + "/shop", "work-" + person)
            self.assertEqual(code, 0, said)
        self.git(person, "switch", "-q", "-C", "changes/" + change, "origin/main")
        for name, text in files.items():
            Path(self.home, "work-" + person, name).write_text(text)
        self.git(person, "add", "-A")
        self.git(person, "commit", "-q", "-m", "work")
        return self.git(person, "push", "origin", "changes/" + change)

    def test_two_people_work_together(self):
        code, said = self.work("ana", "greet", {"greet.py": "x = 1\n"})
        self.assertEqual(code, 0, said)
        self.assertIn("Submitted greet", said)
        self.assertEqual(self.work("ben", "broken", {"test_b.py": FAIL_TEST})[0], 0)
        code, text = self.run_as("ben", "combine shop")
        self.assertEqual(code, 200)
        self.assertRegex(text, r"included\s+greet")
        run = text.split("see run ")[1].split()[0]
        self.assertIn("AssertionError", self.run_as("ana", f"log {run} unit")[1])
        self.assertRegex(self.admin("activity", "shop")[1], r"ben +push +shop  broken")
        code, said = self.git("ben", "push", "origin", "HEAD:refs/heads/changes/greet", "--force")
        self.assertNotEqual(code, 0)
        self.assertNotEqual(self.git("ben", "push", "origin", "HEAD:refs/heads/main")[0], 0)
        self.assertEqual(self.run_as("ben", "drop shop greet")[0], 400)

    def test_large_files_travel_both_ways(self):
        text = "".join(f"line {i} {i * i}\n" for i in range(40000))
        Path(self.home, "big").write_text(text)
        self.assertEqual(self.work("ana", "large", {"large.txt": text})[0], 0)
        self.assertEqual(self.git("ben", "clone", "-q", "-b", "changes/large", self.root + "/shop.git", "work-ben")[0], 0)
        self.assertEqual(Path(self.home, "work-ben/large.txt").read_text(), text)

    def test_nobody_gets_in_without_a_valid_token(self):
        token = self.tokens["ana"]
        for path in ("/", "/run", "/shop/info/refs?service=git-upload-pack", "/shop/git-receive-pack", "/nowhere"):
            for sign_in in (None, "", ":", "ana", "ana:", f":{token}", f"ben:{token}", f"eve:{token}", f"ana:{token}0", f"ana:{token[:-1]}",
                            f"ana:{token.upper()}" if token.upper() != token else "ana:x", "ana\0:" + token):
                code, text = self.ask(path, sign_in, b"people" if path == "/run" else None)
                self.assertEqual(code, 401, (path, sign_in))
                self.assertNotIn("shop", text)
        for odd in ("Basic", "Basic ====", "Basic YQ==YQ==", "Basic %%%%", "Bearer " + token, "Basic " + "QUFB" * 200):
            self.assertEqual(self.ask("/run", None, b"help", {"Authorization": odd})[0], 401, odd)

    def test_a_new_token_replaces_the_old_and_revoke_ends_it(self):
        self.assertEqual(self.run_as("ana", "changes shop")[0], 200)
        old, self.tokens["ana"] = self.tokens["ana"], self.admin("token", "ana")[1].strip()
        self.assertEqual(self.ask("/run", "ana:" + old, b"help")[0], 401)
        self.assertEqual(self.run_as("ana", "help")[0], 200)
        self.assertEqual(self.admin("people")[1], "ana shop\nben shop\n")
        self.assertEqual(self.admin("revoke", "ana")[0], 0)
        self.assertEqual(self.run_as("ana", "help")[0], 401)
        self.assertNotEqual(self.admin("revoke", "ana")[0], 0)
        self.assertNotEqual(self.admin("token", "../x")[0], 0)
        kept = b"".join(file.read_bytes() for file in Path(self.jobs.home).glob("*") if file.is_file())
        self.assertNotIn(self.tokens["ben"].encode(), kept)  # only its digest is kept

    def test_people_can_do_only_what_they_may(self):
        for command in ("people", "grant ana shop", "withdraw ben shop", "token eve", "revoke ben", "export 1 x", "web", "serve ben", "receive", "setup", "x" * 2000):
            self.assertEqual(self.run_as("ana", command)[0], 400, command)
        self.assertEqual(self.run_as("ana", "help", Origin="https://evil.example")[0], 403)
        self.assertEqual(self.run_as("ana", "check shop nothing")[0], 400)
        self.assertEqual(self.ask("/run", "ana:" + self.tokens["ana"])[0], 404)  # looking must not run anything
        self.assertEqual(self.ask("/", "ana:" + self.tokens["ana"]), (200, "Signed in as ana.\n"))
        for path in ("/shop", "/shop/", "/shop/HEAD", "/shop/config", "/shop/../shop/config", "/shop/objects/info/packs",
                     "/../shop/info/refs?service=git-upload-pack", "//info/refs"):
            self.assertEqual(self.ask(path, "ana:" + self.tokens["ana"])[0], 404, path)

    def test_a_failed_result_is_not_reported_as_success(self):
        self.repo.on("bad", {"test_b.py": FAIL_TEST})
        code, text = self.run_as("ana", "check shop bad")
        self.assertEqual(code, 422)
        self.assertIn("fail", text)


if __name__ == "__main__":
    unittest.main()
