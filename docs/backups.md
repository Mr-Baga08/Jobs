# Backups

`jobs backup` makes one tar file with everything Jobs needs to run again. Only the administrator can make or restore one.

- `jobs backup FOLDER` writes `FOLDER/jobs-YYYY-MM-DD-HHMMSS.tar` (in UTC). It keeps the newest 14 such files in that folder and
  deletes the older ones. Use `--keep N` to keep another number. Other files in the folder are never touched.
- `jobs backup -` writes the same tar file to standard output, so you can send it elsewhere.

A backup holds: the database (projects, changes, runs, comments, approvals and the activity list), the logs of the checks, each
project's repository as a Git bundle of all its branches and tags, Jobs' own copy of each project as a bundle, each project's
policy file and its trusted folder, and the SSH keys that Jobs wrote to `~/.ssh/authorized_keys`. The file `contents.json`
inside the tar says what each thing is and where it was.

A backup does **not** hold: the page password (`~/.local/share/jobs/page-password`), the keys for GitHub (make new ones on
the settings page after a restore, and add them on GitHub again), the Plane settings, the change folders in `workspaces`, or
files in your repositories that were never committed. Save those yourself if you need them.

Make one every night with a systemd user timer. Use a folder on another disk, or on a mounted share, as `FOLDER`; the examples
use `/mnt/backup/jobs`. Save this as `~/.config/systemd/user/jobs-backup.service`:

```
[Unit]
Description=Back up Jobs
RequiresMountsFor=/mnt/backup/jobs

[Service]
Type=oneshot
ExecStart=%h/jobs/bin/jobs backup /mnt/backup/jobs
```

And this as `~/.config/systemd/user/jobs-backup.timer`:

```
[Timer]
OnCalendar=*-*-* 02:30:00
Persistent=true

[Install]
WantedBy=timers.target
```

Then run `systemctl --user enable --now jobs-backup.timer`. Run `systemctl --user start jobs-backup` once by hand, and check
that a new file appeared in the folder. Check the timer now and then with `systemctl --user list-timers`.

To send a backup to another computer, run this by hand, or from a timer in place of the folder version:

```
jobs backup - | ssh backup@other-computer 'cat > /srv/jobs/jobs-$(date -u +%Y-%m-%d-%H%M%S).tar'
```

To restore on a new computer, first install Jobs as in [A separate machine](server.md#a-separate-machine), with the same Linux account.
Copy the tar file there, then run `jobs restore FILE`. It puts everything back where it was. It refuses to start if Jobs
already holds projects, changes or runs, and it refuses, before changing anything, if a repository, policy file or trusted
folder already exists at its old place. Move or remove those first. Then run `jobs runs PROJECT` to check.

A backup on the same disk does not protect against a broken disk. Keep at least one copy on another computer or on a
disk that is not in this machine. Restore a backup on a spare computer now and then, so that you know it works.

