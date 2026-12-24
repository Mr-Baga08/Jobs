"""Several people on one Jobs, through a real SSH server that this test starts on this computer only."""
import getpass, os, shutil, socket, subprocess, time, unittest
from pathlib import Path
from support import FAIL_TEST, OK_TEST, PROGRAM, Jobs, Repo, project

SSHD = shutil.which("sshd", path="/usr/sbin:/usr/bin")


@unittest.skipUnless(SSHD, "needs an SSH server program")
class PeopleTests(unittest.TestCase):
    def setUp(self):
        self.repo, self.jobs = Repo(), Jobs()
        self.addCleanup(self.repo.close)
        self.addCleanup(self.jobs.close)
        self.repo.commit({"test_a.py": OK_TEST, "a.txt": "one\n"})
        self.main = self.repo.sha("HEAD")
        project(self.jobs, self.repo, "shop")
        self.home = Path(self.jobs.scratch, "home")  # never the real ~/.ssh
        self.start_server()
        for name in ("ana", "ben"):
            self.key(name)
            self.assertEqual(self.admin("allow", name, f"{self.home}/{name}.pub")[0], 0)
            self.assertEqual(self.admin("grant", name, "shop")[0], 0)

    def start_server(self):
        self.home.mkdir()
        with socket.socket() as free:
            free.bind(("127.0.0.1", 0))
            self.port = free.getsockname()[1]
        self.key("host")
        Path(self.home, "sshd.conf").write_text(
            f"ListenAddress 127.0.0.1\nPort {self.port}\nHostKey {self.home}/host\nPidFile none\nUsePAM no\nStrictModes no\n"
            f"PasswordAuthentication no\nKbdInteractiveAuthentication no\nAuthorizedKeysFile {self.home}/.ssh/authorized_keys\n"
            f"SetEnv XDG_RUNTIME_DIR={os.environ.get('XDG_RUNTIME_DIR', '')} ASAN_OPTIONS=detect_leaks=0\nSubsystem sftp internal-sftp\n")
        server = subprocess.Popen([SSHD, "-D", "-e", "-f", f"{self.home}/sshd.conf"], stderr=subprocess.DEVNULL)
        self.addCleanup(server.wait)
        self.addCleanup(server.terminate)
        for _ in range(100):
            with socket.socket() as probe:
                if probe.connect_ex(("127.0.0.1", self.port)) == 0:
                    return
            time.sleep(0.05)
        self.fail("the SSH server did not start")

    def key(self, name):
        subprocess.run(["ssh-keygen", "-q", "-t", "ed25519", "-N", "", "-C", name, "-f", f"{self.home}/{name}"], check=True)
    def admin(self, *args):
        return self.jobs.cli(*args, env={"HOME": str(self.home)})
    def ssh_options(self, person):
        return ["-F", "/dev/null", "-i", f"{self.home}/{person}", "-o", "IdentitiesOnly=yes", "-o", "IdentityAgent=none", "-o", "BatchMode=yes",
                "-o", "StrictHostKeyChecking=no", "-o", "UserKnownHostsFile=/dev/null", "-o", "LogLevel=ERROR"]
    def ssh(self, person, *words, before=()):
        done = subprocess.run(["ssh", *self.ssh_options(person), *before, "-p", str(self.port), f"{getpass.getuser()}@127.0.0.1", *words],
                              capture_output=True, text=True, timeout=120, stdin=subprocess.DEVNULL)
        return done.returncode, done.stdout, done.stderr
    def git(self, person, *args):
        folder = Path(self.home, "work-" + person)
        env = dict(os.environ, GIT_SSH_COMMAND=" ".join(["ssh", *self.ssh_options(person)]), GIT_CONFIG_GLOBAL="/dev/null")
        who = ["-c", f"user.name={person}", "-c", f"user.email={person}@example.test"]
        done = subprocess.run(["git", *who, *args], cwd=folder if folder.exists() else self.home, env=env, capture_output=True, text=True)
        return done.returncode, done.stdout + done.stderr
    def clone(self, person, name="shop"):
        return self.git(person, "clone", "-q", f"ssh://{getpass.getuser()}@127.0.0.1:{self.port}/{name}", "work-" + person)
    def work(self, person, change, files):
        if not Path(self.home, "work-" + person).exists():
            self.assertEqual(self.clone(person)[0], 0)
        self.git(person, "switch", "-q", "-C", "changes/" + change, "origin/main")
        self.edit(person, files)
        return self.push(person, change)
    def edit(self, person, files, *how):
        for name, text in files.items():
            Path(self.home, "work-" + person, name).write_text(text)
        self.git(person, "add", "-A")
        self.assertEqual(self.git(person, "commit", "-q", "-m", "work", *how)[0], 0)
    def push(self, person, change, *how):
        return self.git(person, "push", *how, "origin", f"HEAD:refs/heads/changes/{change}")
    def sha(self, person):
        return self.git(person, "rev-parse", "HEAD")[1].strip()

    def test_two_people_work_together_with_ordinary_git(self):
        code, said = self.work("ana", "greet", {"greet.py": "x = 1\n"})
        self.assertEqual(code, 0, said)
        self.assertIn("Submitted greet", said)
        self.assertEqual(self.work("ben", "broken", {"test_b.py": FAIL_TEST})[0], 0)
        code, out, err = self.ssh("ben", "combine", "shop")
        self.assertEqual(code, 0, err)
        self.assertRegex(out, r"included\s+greet")
        self.assertRegex(out, r"failed\s+broken: see run (\d+)")
        run = out.split("see run ")[1].split()[0]
        self.assertIn("AssertionError", self.ssh("ben", "log", run, "unit")[1])
        self.git("ana", "fetch", "-q")
        self.assertIn("origin/changes/broken", self.git("ana", "branch", "-r")[1])
        done = self.admin("activity", "shop")[1]
        self.assertRegex(done, r"ana +push +shop  greet  " + self.sha("ana")[:12])
        self.assertRegex(done, r"ben +push +shop  broken")
        self.assertRegex(done, r"ben +combine")
        self.assertEqual(self.repo.git("branch", "--format=%(refname:short)"), "main")
        self.assertEqual(self.repo.sha("main"), self.main)

    def test_only_the_owner_alters_a_change(self):
        self.work("ana", "greet", {"greet.py": "x = 1\n"})
        kept = self.sha("ana")
        self.clone("ben")
        self.git("ben", "switch", "-q", "-c", "mine", "origin/changes/greet")
        self.edit("ben", {"greet.py": "x = 2\n"})
        for how in ((), ("--force",)):
            code, said = self.push("ben", "greet", *how)
            self.assertNotEqual(code, 0)
            self.assertIn("belongs to ana", said)
        self.assertNotEqual(self.git("ben", "push", "origin", "--delete", "changes/greet")[0], 0)
        for command in ("undo", "update", "submit", "drop"):
            code, _, err = self.ssh("ben", command, "shop", "greet")
            self.assertEqual(code, 2)
            self.assertIn("belongs to ana", err)
        self.assertIn(kept[:12], self.ssh("ben", "history", "shop", "greet")[1])
        self.assertIn('"owner": "ana"', self.ssh("ben", "changes", "shop", "--json")[1])
        self.assertEqual(self.push("ben", "greet-2")[0], 0)  # building on it under another name is fine
        self.assertEqual(self.admin("drop", "shop", "greet")[0], 0)

    def test_an_administrator_s_change_is_protected_too(self):
        folder = self.admin("start", "shop", "local")[1].strip()
        Path(folder, "a.txt").write_text("two\n")
        self.assertIn("belongs to " + getpass.getuser(), self.ssh("ana", "submit", "shop", "local")[2])
        before = self.admin("history", "shop", "local")[1]
        Path(folder, "a.txt").write_text("three\n")
        self.assertEqual(self.ssh("ana", "history", "shop", "local")[1], before)  # looking records nothing

    def test_a_rewritten_push_can_be_undone_and_a_change_dropped(self):
        self.work("ana", "greet", {"greet.py": "x = 1\n"})
        first = self.sha("ana")
        self.edit("ana", {"greet.py": "x = 2\n"}, "--amend")
        self.assertNotEqual(self.push("ana", "greet")[0], 0)
        self.assertEqual(self.push("ana", "greet", "--force")[0], 0)
        code, out, _ = self.ssh("ana", "undo", "shop", "greet")
        self.assertIn(first[:12], out)
        self.edit("ana", {"greet.py": "x = 3\n"})
        self.assertNotEqual(self.push("ana", "greet")[0], 0)  # the undo has not been fetched yet
        self.git("ana", "fetch", "-q")
        self.assertEqual(self.git("ana", "rev-parse", "origin/changes/greet")[1].strip(), first)
        self.assertEqual(self.git("ana", "push", "origin", "--delete", "changes/greet")[0], 0)
        self.assertEqual(self.ssh("ana", "changes", "shop")[1], "")
        self.clone("ben")
        self.assertNotIn("greet", self.git("ben", "branch", "-r")[1])

    def test_another_target_is_chosen_with_start(self):
        self.repo.on("release", {"r.txt": "r\n"})
        self.assertIn("changes/hotfix", self.ssh("ana", "start", "shop", "hotfix", "--target", "release")[1])
        self.clone("ana")
        self.git("ana", "switch", "-q", "changes/hotfix")
        self.edit("ana", {"fix.py": "x = 1\n"})
        self.assertEqual(self.push("ana", "hotfix")[0], 0)
        self.assertRegex(self.ssh("ana", "combine", "shop", "--target", "release")[1], r"included\s+hotfix")

    def test_conflicts_are_resolved_on_the_server_or_at_home(self):
        self.work("ana", "one", {"a.txt": "ana\n"})
        code, said = self.work("ben", "two", {"a.txt": "ben\n"})
        self.assertIn("conflicts with one in a.txt", said)
        code, out, _ = self.ssh("ben", "update", "shop", "two", "--with", "one")
        self.assertEqual((code, out.splitlines()[0]), (1, "conflict  a.txt"))
        self.assertIn("resolve the conflicts", self.ssh("ben", "submit", "shop", "two")[2])
        self.assertEqual(self.git("ben", "pull", "-q", "--ff-only", "origin", "changes/two")[0], 0)
        self.assertIn("<<<<<<<", Path(self.home, "work-ben/a.txt").read_text())
        self.edit("ben", {"a.txt": "ana and ben\n"})
        self.assertIn("builds on one", self.push("ben", "two")[1])
        self.assertRegex(self.ssh("ben", "combine", "shop")[1], r"included\s+one\n.*\n?included\s+two")

    def test_a_change_that_ends_up_like_main_is_dropped(self):
        self.work("ana", "x", {"a.txt": "ana\n"})
        self.git("ana", "revert", "--no-edit", "HEAD")  # as when keeping main's side of a conflict
        code, said = self.push("ana", "x")
        self.assertEqual(code, 0, said)
        self.assertIn("x now matches main, so nothing of its own is left. It was dropped", said)
        self.assertEqual(self.admin("changes", "shop")[1], "")
        self.assertIn(" drop ", self.admin("activity", "shop")[1])

    def test_made_up_authors_cannot_spoil_it_for_others(self):
        self.work("ana", "good", {"good.py": "x = 1\n"})
        self.work("ben", "odd", {"odd.py": "x = 1\n"})
        for i, (mail, message) in enumerate([("a\tb\tc@x", "\t\t"), ("jobs@localhost", "bring in nobody"), ("jobs@localhost", "bring in good")]):
            self.git("ben", "-c", f"user.email={mail}", "commit", "-q", "--allow-empty", "-m", message)
            merge = self.git("ben", "-c", f"user.email={mail}", "commit-tree", "HEAD^{tree}", "-p", "HEAD", "-p", "HEAD~1", "-m", message)[1].strip()
            self.git("ben", "reset", "-q", "--hard", merge)
            self.assertEqual(self.push("ben", "odd")[0], 0)
            self.assertRegex(self.ssh("ana", "combine", "shop")[1], r"included\s+good")

    def test_pushes_that_make_no_sense_are_refused(self):
        self.clone("ana")
        self.git("ana", "switch", "-q", "-c", "changes/x")
        self.assertIn("no changes to submit", self.push("ana", "x")[1])
        self.edit("ana", {"b.txt": "b\n"})
        for target in ("main", "new", "changes/a/b", "changes/-x"):
            code, said = self.git("ana", "push", "origin", f"HEAD:refs/heads/{target}")
            self.assertNotEqual(code, 0, target)
            self.assertRegex(said, "push to changes/NAME|not a valid name")
        for target in ("refs/jobs/changes/x", "refs/tags/v1", "refs/namespaces/shared/HEAD"):
            self.assertNotEqual(self.git("ana", "push", "origin", f"HEAD:{target}")[0], 0, target)
        self.git("ana", "switch", "-q", "--orphan", "apart")
        self.edit("ana", {"c.txt": "c\n"})
        self.assertIn("no history in common", self.push("ana", "apart")[1])
        self.assertEqual(self.admin("changes", "shop")[1], "")
        self.assertEqual(self.repo.sha("main"), self.main)

    def test_harmful_file_names_are_refused(self):
        self.clone("ana")
        folder = Path(self.home, "work-ana")
        def made(kind, text):
            return subprocess.run(["git", "hash-object", "--literally", "-t", kind, "-w", "--stdin"], cwd=folder, input=text, capture_output=True).stdout.decode().strip()
        blob = made("blob", b"[core]\n")
        for name in (b"..", b".git", b"a/../../b"):
            tree = made("tree", b"100644 " + name + b"\0" + bytes.fromhex(blob))
            commit = self.git("ana", "commit-tree", tree, "-p", self.main, "-m", "bad")[1].strip()
            self.assertNotEqual(self.git("ana", "push", "origin", f"{commit}:refs/heads/changes/bad")[0], 0, name)

    def test_a_key_opens_nothing_but_jobs(self):
        planted = Path(self.home, "planted")
        for words in (("sh",), ("touch", str(planted)), (f"changes shop; touch {planted}",), (f"changes $(touch {planted})",),
                      (f"git-upload-pack '/shop'; touch {planted}",), (f"git-receive-pack --exec=sh",), ("git-upload-pack '/../../etc'",),
                      (f"git-upload-pack '{self.repo.path}'",), ("git-upload-archive '/shop'",), ("serve ben",), ("receive",)):
            self.assertNotEqual(self.ssh("ana", *words)[0], 0, words)
        self.assertFalse(planted.exists())
        for words in (("allow", "eve", "x"), ("revoke", "ben"), ("people",), ("grant", "ana", "shop"), ("withdraw", "ben", "shop"), ("setup",), ("export", "1", "b"), ("plane", "1", "X-1"), ("save", "shop", "x"),
                      ("register", "x", "/", "--policy", "/x")):
            self.assertIn("only the administrator", self.ssh("ana", *words)[2], words)
        self.assertIn("--folder only works", self.ssh("ana", "check", "shop", "--folder", self.repo.path)[2])
        self.assertEqual(self.ssh("ana", "changes", "shop", before=("-o", "ExitOnForwardFailure=yes", "-R", "0:127.0.0.1:22"))[0], 255)
        listing = subprocess.run(["sftp", *self.ssh_options("ana"), "-P", str(self.port), "-b", "-", f"{getpass.getuser()}@127.0.0.1"],
                                 input="ls /\n", capture_output=True, text=True, timeout=30)
        self.assertNotEqual(listing.returncode, 0)
        code, out, _ = self.ssh("ana", "help")
        self.assertIn("jobs combine", out)
        self.assertNotIn("jobs export", out)

    def test_signing_in_is_given_and_taken_away(self):
        listed = Path(self.home, ".ssh/authorized_keys")
        mine = "ssh-ed25519 AAAAownkey me@laptop"
        listed.write_text(mine + "\n" + listed.read_text())
        self.assertEqual(self.admin("people")[1], "ana shop\nben shop\n")
        self.assertIn("already in", self.admin("allow", "eve", f"{self.home}/ana.pub")[2])
        self.assertIn("not a public SSH key", self.admin("allow", "eve", f"{self.home}/ana")[2])
        self.assertIn("not a valid name", self.admin("allow", 'e" ssh', f"{self.home}/host.pub")[2])
        self.work("ana", "greet", {"greet.py": "x = 1\n"})
        self.assertEqual(self.admin("revoke", "ana")[0], 0)
        self.assertEqual(self.ssh("ana", "changes", "shop")[0], 255)
        self.assertEqual(self.ssh("ben", "changes", "shop")[0], 0)
        self.assertTrue(listed.read_text().startswith(mine + "\n"))
        self.assertIn("greet", self.admin("changes", "shop")[1])
        self.assertEqual(self.admin("revoke", "ana")[0], 2)

    def test_many_pushes_at_once(self):
        for person in ("ana", "ben"):
            self.work(person, "first-" + person, {person + ".txt": "0\n"})
        pushes = []
        for person in ("ana", "ben"):
            url = f"ssh://{getpass.getuser()}@127.0.0.1:{self.port}/shop"
            env = dict(os.environ, GIT_SSH_COMMAND=" ".join(["ssh", *self.ssh_options(person)]))
            pushes += [subprocess.Popen(["git", "push", "-q", url, f"HEAD:refs/heads/changes/{person}-{i}"], cwd=Path(self.home, "work-" + person),
                                        env=env, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True) for i in range(6)]
        failed = [said for push in pushes for said in [push.communicate()[1]] if push.returncode]
        self.assertEqual(failed, [])
        self.assertEqual(len(self.admin("changes", "shop")[1].splitlines()), 14)


class OldStoreTests(unittest.TestCase):
    def test_changes_from_before_people_had_names_stay_usable(self):
        import sqlite3
        repo, jobs = Repo(), Jobs()
        self.addCleanup(repo.close)
        self.addCleanup(jobs.close)
        project(jobs, repo)
        jobs.cli("start", "proj", "old")
        with sqlite3.connect(Path(jobs.home, "jobs.sqlite")) as store:
            store.execute("ALTER TABLE changes DROP COLUMN owner")
            store.execute("DROP TABLE activity")
        self.assertEqual(jobs.cli("start", "proj", "new")[0], 0)
        self.assertEqual(jobs.cli("drop", "proj", "old")[0], 0)


if __name__ == "__main__":
    unittest.main()
