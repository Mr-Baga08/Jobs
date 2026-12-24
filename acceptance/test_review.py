"""Review of submitted changes: differences, comments, approvals, and the policy that asks for approvals.

Ana and Ben sign in over HTTP, as they would through the web server. The administrator uses the command line.
"""
import base64, json, os, re, subprocess, threading, unittest, urllib.error, urllib.request
from http.server import ThreadingHTTPServer
from pathlib import Path
from support import FAIL_TEST, OK_TEST, Jobs, Repo, project
from test_web import Bridge


class Signed:
    """People who sign in to one Jobs over HTTP, each pushing with ordinary Git."""
    def __init__(self, jobs, repo, name="shop"):
        self.jobs, self.repo, self.name = jobs, repo, name
        self.home = Path(jobs.scratch, "home")  # never the real ~/.ssh
        self.home.mkdir()
        self.tokens = {person: jobs.cli("token", person, env=self.env())[1].strip() for person in ("ana", "ben")}
        for person in self.tokens:
            assert jobs.cli("grant", person, name, env=self.env())[0] == 0
        self.server = ThreadingHTTPServer(("127.0.0.1", 0), Bridge)
        self.server.env = jobs.env(self.env())
        threading.Thread(target=self.server.serve_forever, daemon=True).start()
        self.root = f"http://127.0.0.1:{self.server.server_port}"

    def env(self):
        return {"HOME": str(self.home)}
    def close(self):
        self.server.shutdown()
        self.server.server_close()
    def ask(self, person, command):
        auth = "Basic " + base64.b64encode(f"{person}:{self.tokens[person]}".encode()).decode()
        request = urllib.request.Request(self.root + "/run", command.encode(), {"Authorization": auth})
        try:
            with urllib.request.urlopen(request, timeout=120) as reply:
                return reply.status, reply.read().decode()
        except urllib.error.HTTPError as refusal:
            with refusal:
                return refusal.code, refusal.read().decode()
    def git(self, person, *args):
        helper = f"!f() {{ echo username={person}; echo password={self.tokens[person]}; }}; f"
        env = dict(os.environ, GIT_CONFIG_GLOBAL="/dev/null", GIT_TERMINAL_PROMPT="0")
        folder = self.home / ("work-" + person)
        done = subprocess.run(["git", "-c", f"user.name={person}", "-c", f"user.email={person}@example.test",
                               "-c", f"credential.helper={helper}", *args],
                              cwd=folder if folder.exists() else self.home, env=env, capture_output=True, text=True)
        return done.returncode, done.stdout + done.stderr
    def push(self, person, change, files):
        """Commit files on the change (on top of its earlier work) and push. Returns the full ID of the new version."""
        if not (self.home / ("work-" + person)).exists():
            assert self.git(person, "clone", "-q", f"{self.root}/{self.name}", "work-" + person)[0] == 0
        if self.git(person, "rev-parse", "-q", "--verify", "changes/" + change)[0] == 0:
            self.git(person, "switch", "-q", "changes/" + change)
        else:
            self.git(person, "switch", "-q", "-c", "changes/" + change, "origin/main")
        for rel, text in files.items():
            Path(self.home, "work-" + person, rel).write_text(text)
        self.git(person, "add", "-A")
        self.git(person, "commit", "-q", "-m", "work")
        pushed = self.git(person, "push", "-q", "origin", "changes/" + change)
        assert pushed[0] == 0, pushed[1]
        return self.git(person, "rev-parse", "HEAD")[1].strip()


class ReviewTests(unittest.TestCase):
    def setUp(self):
        self.repo, self.jobs = Repo(), Jobs()
        self.addCleanup(self.repo.close)
        self.addCleanup(self.jobs.close)
        self.repo.commit({"test_a.py": OK_TEST, "a.txt": "one\n"})
        self.policy()
        self.people = Signed(self.jobs, self.repo)
        self.addCleanup(self.people.close)

    def policy(self, **settings):
        project(self.jobs, self.repo, "shop", settings=settings)
    def admin(self, *args, code=0):
        done = self.jobs.cli(*args)
        self.assertEqual(done[0], code, f"{args}: {done[1]}{done[2]}")
        return done[1] + done[2]
    def listed(self, name):
        return next(change for change in json.loads(self.admin("changes", "shop", "--json")) if change["name"] == name)
    def greet(self):
        """Ana submits greet.py; returns its version."""
        return self.people.push("ana", "greet", {"greet.py": "x = 1\n"})
    def approve(self, person, version):
        return self.people.ask(person, f"approve shop greet {version}")[0]
    def combined_run(self):
        return json.loads(self.admin("combine", "shop", "--json"))["run_id"]

    def test_diff_shows_the_submitted_version_only(self):
        self.greet()
        self.repo.commit({"later.py": "z = 1\n"}, "main moves on after the submit")
        code, shown = self.people.ask("ana", "diff shop greet")
        self.assertEqual(code, 200)
        self.assertIn("+x = 1", shown)
        self.assertNotIn("later.py", shown)

    def test_edits_after_submit_do_not_change_the_diff(self):
        folder = self.admin("start", "shop", "idea").strip()
        Path(folder, "idea.py").write_text("a = 1\n")
        self.admin("submit", "shop", "idea")
        before = self.admin("diff", "shop", "idea")
        Path(folder, "idea.py").write_text("a = 2\n")
        self.assertEqual(self.admin("diff", "shop", "idea"), before)
        self.assertIn("+a = 1", before)

    def test_diff_refuses_unknown_and_unsubmitted_changes(self):
        self.admin("start", "shop", "idle")
        self.assertIn("has not been submitted", self.admin("diff", "shop", "idle", code=2))
        self.assertIn("there is no change", self.admin("diff", "shop", "nothing", code=2))

    def test_anyone_signed_in_may_read_a_difference(self):
        self.greet()
        code, shown = self.people.ask("ben", "diff shop greet")
        self.assertEqual(code, 200)
        self.assertIn("+x = 1", shown)

    def test_comment_keeps_the_whole_text(self):
        self.greet()
        self.admin("comment", "shop", "greet", "-x", "--flag", "'quoted'", "é")
        self.assertIn("-x --flag 'quoted' é", self.admin("notes", "shop", "greet"))

    def test_empty_and_very_long_comments_are_refused(self):
        self.greet()
        self.assertIn("needs some text", self.admin("comment", "shop", "greet", "  ", code=2))
        self.assertIn("needs some text", self.admin("comment", "shop", "greet", "", code=2))
        self.assertIn("too long", self.admin("comment", "shop", "greet", "x" * 10001, code=2))
        self.admin("comment", "shop", "greet", "x" * 10000)
        self.assertIn("x" * 10000, self.admin("notes", "shop", "greet"))

    def test_over_http_a_command_is_limited_to_1000_characters(self):
        self.greet()
        head = "comment shop greet "
        self.assertEqual(self.people.ask("ben", head + "a" * (1000 - len(head)))[0], 200)
        code, text = self.people.ask("ben", head + "a" * (1001 - len(head)))
        self.assertEqual(code, 400)
        self.assertIn("too long", text)

    def test_notes_list_comments_and_approvals_in_order(self):
        version = self.greet()
        self.people.ask("ben", "comment shop greet first")
        self.approve("ben", version)
        self.people.ask("ana", "comment shop greet second")
        kinds = re.findall(r"(comment|approve)\s+[0-9a-f]{12}", self.people.ask("ben", "notes shop greet")[1])
        self.assertEqual(kinds, ["comment", "approve", "comment"])

    def test_nobody_approves_their_own_change(self):
        version = self.greet()
        self.assertEqual(self.approve("ana", version), 400)
        mine = self.admin("start", "shop", "mine").strip()
        Path(mine, "m.py").write_text("m = 1\n")
        mine_version = json.loads(self.admin("submit", "shop", "mine", "--json"))["version"]
        self.assertIn("must approve", self.admin("approve", "shop", "mine", mine_version, code=2))

    def test_approval_needs_the_full_current_version(self):
        old = self.greet()
        self.assertEqual(self.people.ask("ben", f"approve shop greet {old[:12]}")[0], 400)
        self.assertEqual(self.listed("greet")["approved_by"], [])
        self.people.push("ana", "greet", {"greet.py": "x = 2\n"})
        code, text = self.people.ask("ben", f"approve shop greet {old}")
        self.assertEqual(code, 400)
        self.assertIn("read that one first", text)

    def test_unknown_change_cannot_be_approved(self):
        version = self.greet()
        self.assertEqual(self.people.ask("ben", f"approve shop nothing {version}")[0], 400)

    def test_a_new_submit_drops_the_old_approval(self):
        old = self.greet()
        self.assertEqual(self.approve("ben", old), 200)
        self.assertIn("approved by ben", self.admin("changes", "shop"))
        self.people.push("ana", "greet", {"greet.py": "x = 2\n"})
        self.assertEqual(self.listed("greet")["approved_by"], [])
        self.assertEqual(json.loads(self.people.ask("ana", "changes shop --json")[1])[0]["approved_by"], [])
        self.assertNotIn("approved by", self.admin("changes", "shop"))

    def test_export_needs_approval_when_the_policy_asks(self):
        self.policy(approvals=1)
        version = self.greet()
        run = self.combined_run()
        self.assertIn("0 of the 1 approvals", self.admin("export", str(run), "reviewed", code=2))
        self.assertEqual(self.approve("ben", version), 200)
        self.admin("export", str(run), "reviewed")
        self.repo.git("rev-parse", "--verify", "reviewed")

    def test_dropping_a_change_does_not_hide_that_nobody_approved_it(self):
        self.policy(approvals=1)
        self.approve("ben", self.greet())
        self.people.push("ana", "sneaky", {"sneaky.py": "x = 1\n"})
        run = self.combined_run()
        self.people.ask("ana", "drop shop sneaky")
        self.assertIn("sneaky has 0 of the 1 approvals", self.admin("export", str(run), "reviewed", code=2))

    def test_a_comment_can_not_pose_as_something_else(self):
        self.people.push("ana", "greet", {"greet.py": "x = 1\n"})
        forged = "fine\n2026-01-01 00:00:00 UTC  ben          approve"
        self.admin("comment", "shop", "greet", forged)
        self.assertNotRegex(self.admin("notes", "shop", "greet"), r"(?m)^2026-01-01")
        self.assertIn("control characters", self.admin("comment", "shop", "greet", "a\x1b[2Jb", code=2))

    def test_two_approvals_need_two_different_people(self):
        self.policy(approvals=2)
        version = self.greet()
        self.approve("ben", version)
        self.approve("ben", version)  # the same person twice counts once
        self.assertEqual(self.listed("greet")["approved_by"], ["ben"])
        run = self.combined_run()
        self.assertIn("1 of the 2 approvals", self.admin("export", str(run), "reviewed", code=2))
        self.admin("approve", "shop", "greet", version)
        self.admin("export", str(run), "reviewed")

    def test_a_check_run_is_refused_when_approval_is_needed(self):
        self.policy(approvals=1)
        self.repo.on("feature", {"f.py": "f = 1\n"})
        run = json.loads(self.admin("check", "shop", self.repo.sha("feature"), "--target", "main", "--json"))["run_id"]
        self.assertIn("did not come from combining", self.admin("export", str(run), "reviewed", code=2))

    def test_without_the_setting_export_asks_for_no_approval(self):
        self.greet()
        self.admin("export", str(self.combined_run()), "plain")
        self.repo.git("rev-parse", "--verify", "plain")

    def test_negative_or_text_approvals_are_refused_as_a_policy(self):
        for value, message in (("-1", "must not be negative"), ('"two"', "wrong kind of value")):
            path = Path(self.jobs.scratch, "bad.toml")
            path.write_text(f"approvals = {value}\n")
            code, _, err = self.jobs.cli("register", "shop", self.repo.path, "--policy", str(path))
            self.assertNotEqual(code, 0)
            self.assertIn(message, err)

    def test_changes_show_the_outcome_for_the_submitted_version_only(self):
        self.greet()
        self.admin("combine", "shop")
        self.assertEqual(self.listed("greet")["outcome"], "included")
        self.people.push("ana", "greet", {"greet.py": "x = 2\n"})
        self.assertIsNone(self.listed("greet")["outcome"])
        self.assertIn("submitted", self.admin("changes", "shop"))
        version = self.people.push("ana", "greet", {"test_b.py": FAIL_TEST})
        self.admin("combine", "shop", code=1)  # nothing passes, so there is no run
        self.assertEqual((self.listed("greet")["outcome"], self.listed("greet")["submitted"]), ("failed", version))

    def test_a_dropped_change_starts_without_notes_outcome_or_approvals(self):
        version = self.greet()
        self.approve("ben", version)
        self.people.ask("ben", "comment shop greet old remark")
        self.admin("combine", "shop")
        self.admin("drop", "shop", "greet")
        folder = self.admin("start", "shop", "greet").strip()
        Path(folder, "greet.py").write_text("x = 9\n")
        self.admin("submit", "shop", "greet")
        self.assertEqual(self.admin("notes", "shop", "greet"), "")
        self.assertIsNone(self.listed("greet")["outcome"])
        self.assertEqual(self.listed("greet")["approved_by"], [])


if __name__ == "__main__":
    unittest.main()
