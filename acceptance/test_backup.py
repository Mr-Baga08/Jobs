"""Backups: a round trip into a new JOBS_HOME, the refusals, standard output, pruning, and the machine check."""
import io, json, re, shutil, subprocess, tarfile, unittest
from pathlib import Path
from types import SimpleNamespace
from support import JOBS_DIR, OK_TEST, PROGRAM, Jobs, PageServer, Repo, project


class BackupTests(unittest.TestCase):
    maxDiff = None
    def setUp(self):
        self.repo, self.jobs = Repo(), Jobs()
        self.addCleanup(self.repo.close)
        self.addCleanup(self.jobs.close)
        self.home = Path(self.jobs.scratch, "home")  # never the real ~/.ssh
        self.home.mkdir()
        self.backups = Path(self.jobs.scratch, "backups")
        self.backups.mkdir()
        self.repo.commit({"test_a.py": OK_TEST, "a.txt": "one\n"})
        project(self.jobs, self.repo, "shop", trusted={"helper.txt": "help\n"})

    def admin(self, *args):
        return self.jobs.cli(*args, env={"HOME": str(self.home)})

    def make_state(self):
        """A project with a run, a submitted change, a comment and a person who may sign in."""
        folder = self.admin("start", "shop", "greet")[1].strip()
        Path(folder, "greet.py").write_text("x = 1\n")
        self.assertEqual(self.admin("save", "shop", "greet", "-m", "greet")[0], 0)
        self.assertEqual(self.admin("submit", "shop", "greet")[0], 0)
        self.assertEqual(self.admin("combine", "shop")[0], 0)
        self.assertEqual(self.admin("comment", "shop", "greet", "looks good")[0], 0)
        subprocess.run(["ssh-keygen", "-q", "-t", "ed25519", "-N", "", "-f", f"{self.home}/ana"], check=True)
        self.assertEqual(self.admin("allow", "ana", f"{self.home}/ana.pub")[0], 0)
        self.assertEqual(self.admin("token", "ben")[0], 0)
        self.assertEqual(self.admin("grant", "ana", "shop")[0], 0)  # every table comes back, also newer ones such as access

    def snapshot(self, home):
        """What the commands print, with the JOBS_HOME named by where it is, and without the change folders, which a backup leaves out."""
        run = self.admin("runs", "shop")[1].split()[0]
        outputs = {"changes": self.admin("changes", "shop")[1], "runs": self.admin("runs", "shop")[1],
                   "history": self.admin("history", "shop", "greet")[1], "log": self.admin("log", run, "unit")[1],
                   "status": self.admin("status", run, "--json")[1], "notes": self.admin("notes", "shop", "greet")[1],
                   "people": self.admin("people")[1]}
        for name, text in outputs.items():
            text = re.sub(r"\s*\S*workspaces/\S*", "", text)
            for path in {home, str(Path(home).resolve())}:
                text = text.replace(path, "<JOBS_HOME>")
            outputs[name] = text
        return outputs

    def make_backup(self, *options):
        code, out, err = self.admin("backup", str(self.backups), *options)
        self.assertEqual(code, 0, err)
        return Path(re.search(r"Wrote (\S+)", out).group(1))

    def test_round_trip_into_a_new_home(self):
        self.make_state()
        before = self.snapshot(self.jobs.home)
        main_before = self.repo.sha("main")
        self.assertIn("ana", self.admin("people")[1])
        backup = self.make_backup()
        with tarfile.open(backup) as archive:
            names = archive.getnames()
        self.assertIn("./contents.json", names)
        self.assertFalse(any("page-password" in name or "/work" in name for name in names))
        self.assertIn("backup", self.admin("activity")[1])
        # The originals are gone: the developer's repository, the policy, the trusted folder, the JOBS_HOME and the SSH key.
        shutil.rmtree(self.repo.path)
        shutil.rmtree(self.jobs.home)
        Path(self.jobs.scratch, "shop.toml").unlink()
        shutil.rmtree(Path(self.jobs.scratch, "trusted"))
        Path(self.home, ".ssh", "authorized_keys").unlink()
        self.jobs.home = str(Path(self.jobs.scratch, "new-home"))
        code, _, err = self.admin("restore", str(backup))
        self.assertEqual(code, 0, err)
        self.assertEqual(self.snapshot(self.jobs.home), before)
        self.assertEqual(self.repo.git("rev-parse", "--is-bare-repository"), "false")
        self.assertIn("main", self.repo.git("branch", "--format=%(refname:short)"))
        self.assertEqual(self.repo.sha("main"), main_before)
        store = Path(self.jobs.home, "repos", "shop.git")
        self.assertEqual(subprocess.run(["git", "-C", store, "rev-parse", "--is-bare-repository"], capture_output=True, text=True).stdout.strip(), "true")
        self.assertIn(f"JOBS_HOME={Path(self.jobs.home).resolve()} ", Path(self.home, ".ssh", "authorized_keys").read_text())
        self.assertIn("ana", self.admin("people")[1])

    def test_restore_keeps_other_lines_of_authorized_keys(self):
        self.make_state()
        backup = self.make_backup()
        Path(self.home, ".ssh").mkdir(exist_ok=True)
        Path(self.home, ".ssh", "authorized_keys").unlink()
        Path(self.home, ".ssh", "authorized_keys").write_text("ssh-ed25519 AAAAforeign someone\n")
        shutil.rmtree(Path(self.jobs.scratch, "trusted"))
        Path(self.jobs.scratch, "shop.toml").unlink()
        shutil.rmtree(self.repo.path)
        self.jobs.home = str(Path(self.jobs.scratch, "new-home"))
        self.assertEqual(self.admin("restore", str(backup))[0], 0)
        text = Path(self.home, ".ssh", "authorized_keys").read_text()
        self.assertIn("ssh-ed25519 AAAAforeign someone\n", text)
        self.assertEqual(text.count("serve ana"), 1)

    def test_refuses_a_home_that_already_has_data(self):
        self.make_state()
        backup = self.make_backup()
        before = self.snapshot(self.jobs.home)
        code, _, err = self.admin("restore", str(backup))
        self.assertEqual(code, 2)
        self.assertIn("already has projects", err)
        self.assertEqual(self.snapshot(self.jobs.home), before)

    def test_refuses_over_existing_paths_before_changing_anything(self):
        self.make_state()
        backup = self.make_backup()
        self.jobs.home = str(Path(self.jobs.scratch, "new-home"))  # empty, but the repository is still there
        code, _, err = self.admin("restore", str(backup))
        self.assertEqual(code, 2)
        self.assertIn("already exist", err)
        self.assertFalse(Path(self.jobs.home, "repos", "shop.git").exists())
        self.assertFalse(Path(self.jobs.home, "logs").exists())

    def test_a_dash_writes_a_tar_to_standard_output(self):
        self.make_state()
        done = subprocess.run([PROGRAM, "backup", "-"], cwd=JOBS_DIR, env=self.jobs.env({"HOME": str(self.home)}), capture_output=True, timeout=900)
        self.assertEqual(done.returncode, 0, done.stderr.decode())
        self.assertEqual(done.stderr, b"")
        with tarfile.open(fileobj=io.BytesIO(done.stdout)) as archive:
            self.assertIn("./contents.json", archive.getnames())
        self.assertEqual(list(self.backups.iterdir()), [])  # nothing was written to a folder

    def test_keep_removes_only_the_oldest_backup_files(self):
        old = [self.backups / f"jobs-2020-01-01-00000{i}.tar" for i in (1, 2, 3)]
        for path in old:
            path.write_text("old")
        others = [self.backups / "notes.tar", self.backups / "jobs-2020-01-01-000001.tar.bak", self.backups / ".jobs-x.tar.partial"]
        for path in others:
            path.write_text("keep me")
        new = self.make_backup("--keep", "2")
        self.assertEqual(sorted(p.name for p in self.backups.iterdir() if p.name.startswith("jobs-") and p.name.endswith(".tar")),
                         [old[2].name, new.name])
        for path in others:
            self.assertEqual(path.read_text(), "keep me")
        self.assertEqual(self.admin("backup", str(self.backups), "--keep", "0")[0], 2)

    def test_a_repository_without_commits_is_noted_not_an_error(self):
        empty = Path(self.jobs.scratch, "empty")
        subprocess.run(["git", "init", "-q", str(empty)], check=True)
        project(self.jobs, SimpleNamespace(path=str(empty)), "blank")
        backup = self.make_backup()
        with tarfile.open(backup) as archive:
            contents = json.loads(archive.extractfile("./contents.json").read())
        blank = [item for item in contents["items"] if item.get("project") == "blank" and item["kind"] == "repository"]
        self.assertEqual(blank[0]["file"], "")
        self.assertIn("no commits", blank[0]["description"])

    def test_the_folder_must_exist(self):
        code, _, err = self.admin("backup", str(self.backups / "missing"))
        self.assertEqual(code, 2)
        self.assertIn("is not a folder", err)


class MachineTests(PageServer, unittest.TestCase):
    def setUp(self):
        self.jobs = Jobs()
        self.addCleanup(self.jobs.close)
        self.prepare()
        self.start({})

    def test_the_machine_reports_a_missing_backup(self):
        self.assertIn("Backup: No backup in the last 2 days. Run jobs backup FOLDER every night", self.get()[1])
        folder = Path(self.jobs.scratch, "backups")
        folder.mkdir()
        code, _, err = self.jobs.cli("backup", str(folder), env={"HOME": str(self.home)})
        self.assertEqual(code, 0, err)
        self.assertNotIn("No backup in the last 2 days", self.get()[1])


if __name__ == "__main__":
    unittest.main()
