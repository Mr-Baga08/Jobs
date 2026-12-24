<img src="docs/logo.svg" alt="Jobs" width="160">

# Jobs

Jobs lets several agents, or people, change one Git repository at the same time, and tells you which of their changes
**work together**.

It takes the best of two worlds. **Git** stores everything, so every Git tool keeps working. **Pijul's** idea decides how work
is combined: a change is a set of edits, not a snapshot.

- Every change has its own folder, and every saved version can be brought back.
- Submitted changes are united all at once. The order in which they arrive never changes the resulting code.
- Where edits touch, files are united function by function, in Python, C, C++, Java, JavaScript, TypeScript, Go, Rust and more.
- A change built on another one can land without it, if its own edits make sense alone.
- A change that conflicts or breaks the tests is set aside. The others go ahead.
- Jobs warns when one change uses something another removes. **Only tests decide** what passes.
- People and agents can comment on a change and approve it. A policy can require approvals before a result is published.

Jobs never changes your checkout, and changes your branches only if you ask it to. When you ask, it adds one new branch
holding exactly what was tested, or opens a pull request for it. With `land = true` it moves the main branch forward itself.

Jobs is one program without a background service. It uses about 10 MB of memory, and most commands take 0.01 to 0.1 seconds.
It needs Linux with systemd 254+, Git and bubblewrap 0.8+, and `curl` for Plane. Checks need whatever your tests need.

```
sudo apt install g++ cmake zlib1g-dev libssl-dev libexpat1-dev    # only to build it; g++ 13 or later
cmake -S . -B build && cmake --build build -j                     # creates bin/jobs
echo "alias jobs='$PWD/bin/jobs'" >> ~/.bashrc                    # to type just `jobs`; for zsh, use ~/.zshrc
```

Shells have a command of their own called `jobs`. The alias replaces it where you type. Scripts and agents need the full path of `bin/jobs`.

With Claude Code, open this folder and say "set up Jobs". The skill in `.claude/skills` then leads you from here to a first change.
[Getting the best out of Jobs](docs/Getting-the-best-out-of-Jobs.md) explains good habits.

## A working day

```
jobs register shop ~/code/shop --policy policies/shop.toml    # once

jobs start shop fix-total        # prints a folder; let an agent work there
jobs start shop add-report       # another agent, another folder
jobs save shop fix-total -m "Handle empty orders"
jobs undo shop fix-total         # that went wrong, go back

jobs submit shop fix-total       # warns about links to other submitted changes; testing starts by itself
jobs submit shop add-report
jobs changes shop                # the outcome of each submitted change, once it has been tested
jobs runs shop                   # the run numbers
jobs export 12 ready-to-merge    # run 12 becomes a new branch for you to review and merge
```

| Command | What it does |
|---|---|
| `register PROJECT REPO --policy FILE` | Add a project, or change its repository or policy |
| `unregister PROJECT` | Take a project out of Jobs. Nothing is deleted, and `register` brings it back |
| `start PROJECT CHANGE [--target main] [--from COMMIT]` | Create a change and its folder, optionally from existing work |
| `save PROJECT CHANGE [-m TEXT]` | Record the folder, except files that `.gitignore` excludes. `undo`, `update`, `submit`, `history` and `drop` save first on their own |
| `history PROJECT CHANGE` | List every recorded version, newest first, including undone ones |
| `undo PROJECT CHANGE [--to VERSION]` | Go back one version, or to any version in the history |
| `update PROJECT CHANGE [--with OTHER]` | Bring in the latest target branch, or another submitted change. Conflicts are left marked in the files; exit code 1 |
| `submit PROJECT CHANGE [--json]` | Offer the current version. Refused while conflict markers remain |
| `drop PROJECT CHANGE` | Forget a change and delete its folder, including files Git ignores. Prints its last version |
| `changes PROJECT [--json]` | List changes, with the outcome of each submitted version and who approved it |
| `diff PROJECT CHANGE` | Show how a submitted change differs from its target branch |
| `comment PROJECT CHANGE TEXT...` | Leave a comment on a submitted change |
| `approve PROJECT CHANGE VERSION` | Approve one submitted version, by its full ID |
| `notes PROJECT CHANGE` | List the comments and approvals on a change |
| `combine PROJECT [--target main] [--json]` | Find the submitted changes that work together |
| `export RUN_ID BRANCH` | Publish a verified run as a new branch in the repository |
| `pull-request RUN_ID BRANCH [--title TEXT]` | Administrator only. Push a run as a branch and open a GitHub pull request |
| `release PROJECT VERSION [--target main] [--remote origin]` | Administrator only. Tag the tested main branch and push both to another server |
| `check PROJECT COMMIT [--target main] [--rerun] [--json]` | Test one existing commit against a branch |
| `check PROJECT --folder DIR` | Test a checkout as it is now, including uncommitted files that Git does not ignore |
| `status RUN_ID [--json]`, `runs PROJECT` | Show what results mean now |
| `log RUN_ID CHECK` | Show what one check printed |
| `activity [PROJECT]` | List who did what |
| `setup [--port 8737] [--listen ADDRESS --for ADDRESS]` | Offer a page to check the machine and set up people, projects and what must pass |
| `allow PERSON PUBLIC_KEY_FILE`, `token PERSON`, `revoke PERSON`, `people` | Decide who can sign in, over SSH with a key or over HTTPS with a token |
| `plane RUN_ID WORK_ITEM` | Show a run as a comment on a Plane work item such as `SHOP-12` |

Exit codes: **0** success or verified, **1** not verified or conflicts to resolve, **2** usage or setup error.

## How combining works

1. Turn every submitted change into edits to the target branch, and apply all of them at once. If two changes conflict, the one
   submitted first stays and the other is set aside.
2. Test the result once. If it passes, that is the answer.
3. If it fails, split the changes in half and repeat, so only the ones that break something are set aside.

What happens to edits that meet in one file:

| Edits | Result |
|---|---|
| To different lines | All are applied |
| Different functions, or new ones in one place | All are kept, function by function |
| The same edit twice | Counts once |
| To the same lines, with at least two unchanged words between them | Both are applied, and `submit` warns about it |
| Closer than that, or a removed and an edited function | Conflict, for a person or agent to decide |
| New statements in one place | Conflict, because statements run in order |
| JSON, Ignition, and Rockwell, TwinCAT and B&R XML files | United by name and setting, not by line |
| PLC logic that names the same tag | Conflict, even if Git would combine it |
| A PLC safety program | The change is `held` and never combined. A qualified person reviews and merges it |

If a change took over another one with `update --with`, Jobs works out which edits are its own. They land alone if they apply
without the other change and use no names from it; `reason` then says `without NAME`. Otherwise the other work comes along
and `reason` says `needs and includes NAME`.

The final combination has always been tested as a whole. If something fails and the target branch
also fails on its own, Jobs stops and says so instead of blaming a change. A change that repairs the target can still pass.
Changes already in the target branch are skipped. `--json` prints `run_id` (null if nothing passed) and `changes`, a list of
`{name, outcome, reason, related}` where `outcome` is `included`, `conflict`, `failed` or `held`.

## Automatic testing

After every push or submit, Jobs starts a combine by itself, in the background, through `systemd-run --user`. No service is
needed, but a systemd user session must be running. Pushes in quick succession share a run. The page of `jobs setup` has a
button for the same test. Set `test_after_submit = false` in the policy to stop this; then run `jobs combine` yourself.
With `land = true`, a result that passes and has its approvals also moves the main branch, after this test or after
`jobs combine`.

## Review

The page of `jobs setup` shows each project's changes, their differences, results, logs and comments, and lets the
administrator comment and approve. The commands below also work for people who sign in over SSH or HTTPS, and they can
open the same review pages with their own link.

While the page [stays open](#a-separate-machine) (`jobs setup --listen ADDRESS --for ADDRESS`), a person asks for a link:

```
ssh jobs@build-server page           # or: curl -u ana https://jobs.example.com/run -d page  (curl.exe in Windows PowerShell)
```

The pages show what to do next, with the command that does the same beside it: how to clone a project and push a first
change, what a failed or conflicting change needs, an Approve button for others' changes, and Drop for your own. On your
first page you can add your own SSH key (`cat ~/.ssh/id_ed25519.pub` prints it, on macOS, Linux and Windows PowerShell)
and make a token for HTTPS. Git and the commands work the same from Windows with Git for Windows, and from macOS.

- The link works for 12 hours, from any computer that reaches the page. **Do not forward it:** whoever opens it is you.
  The page itself is plain HTTP inside the office network, so others on that network could read the link and what you see.
- You see only your projects. You can read them, comment and approve. The settings, `Test now` and everything else stay
  with the administrator, who uses the password from the `--for` computer only.
- `jobs revoke` and `jobs withdraw` end access at once.

To offer the page through a web server such as nginx on the same computer, with HTTPS in front of it:

- Put the public address, such as `https://jobs.example.com`, in `$JOBS_HOME/page-public-address`; links then use it.
- Forward to the `--listen` address and port and leave the `Host` header as nginx sets it by default.
- Make nginx connect from 127.0.0.1 (`proxy_bind 127.0.0.1;`) and send `X-Forwarded-Proto $scheme`, or `https` if HTTPS
  ends before nginx. The cookie is then marked `Secure`.
- Do not give 127.0.0.1 to `--for`: everything nginx forwards would count as the administrator's computer. Jobs never
  believes `X-Forwarded-For` or similar headers. So the settings page is never offered at the public address.

**Signing in with Zoho.** At the public https address, people can sign in with their company Zoho account instead of a link.
Register Jobs in Zoho's API console as a server-based application, with the homepage `https://jobs.example.com` and the
redirect address `https://jobs.example.com/auth/zoho/callback`. Enter the client ID, the client secret and the company's
domains, such as `example.com example.org`, under Sign-in with Zoho on the settings page. The secret is kept in
`~/.config/jobs/zoho.env`, readable by the Jobs account only, and never shown again.

- Only an address that Zoho has verified, at one of those domains, gets in. Each sign-in lasts 12 hours.
- The first sign-in makes a person named after the address, such as `anil-kumar`, with no projects. Tick their projects on
  the settings page. A name that anybody used before is never handed to somebody else.
- Jobs asks Zoho itself, over https, for proof of who signed in (OpenID Connect with state and PKCE), and checks that the
  proof comes from Zoho's server for that person's region, is meant for Jobs, and has not expired.
- `jobs revoke` ends a person's sign-in. A colleague whose Zoho account is closed can no longer sign in; revoke them as well to end a sign-in that is still open.


- Nobody can approve their own change. An approval is for one version, and the next submit makes it stop counting.
- `approve` needs the full version ID, which `diff` prints first.
- With `approvals = N` in the policy, `export` and `pull-request` need N different people to approve every included change.
  They refuse runs made with `check`, because those hold no submitted changes.
- `pull-request` is for the administrator only. It exports the run, pushes only `BRANCH` to `origin` and opens a pull
  request with GitHub's `gh`, which must be installed and signed in with `gh auth login`. Jobs keeps no GitHub password.
  The description lists each change with its owner and approvers, and each check.
  Jobs sends nothing to `origin` otherwise, except with `jobs release`.

## The main branch and releases

With `land = true` in the policy, the Jobs server is the everyday home of the code. Each change is submitted, tested and
approved there, and then lands: the target branch of the registered repository moves forward to exactly what was tested.
GitHub, or another server, only receives the versions that you release.

- A result lands when it is verified and every change in it has its approvals. With `approvals = 0` that is as soon as the
  tests pass. An approval that comes later lands it then. The other submitted changes are tested again, against the new branch.
- Approved changes do not wait for the others: when only some changes in a result have their approvals, those are tested
  again on their own, and that result lands. A landed change is listed as `landed`.
- Each landing adds one commit, `Land run N`, holding exactly the tested files and naming the changes in it. The commits of
  the changes themselves, such as one that still had conflict markers, stay out of the branch's history.
- If you push a change that no longer differs from the target, for example after keeping the other side of a conflict, it is
  dropped. Its last version is kept, as with `drop`.
- The branch moves only from the commit that was tested against. If somebody else moved it, nothing is overwritten, and the
  next approval or submit tests again. A change to a safety program is `held`, so it never lands.
- Register a bare repository (`git clone --bare`). Jobs refuses to move a branch that is checked out, because the files
  there would no longer match, and `changes` then says `not landed` and why.

```
git clone --bare ~/code/shop /srv/git/shop.git                    # the repository that Jobs works with
git -C /srv/git/shop.git remote remove origin                     # it pointed to the folder that was copied
git -C /srv/git/shop.git remote add origin git@github.com:acme/shop.git
jobs register shop /srv/git/shop.git --policy policies/shop.toml  # the policy has land = true
jobs release shop v1.4.0                                          # tag the main branch and send both to origin
```

The settings page does the same without commands. Under each project, **GitHub** takes the repository, such as
`example/shop`. Jobs makes a key for that project only and shows it: add it on GitHub under the repository's Settings,
Deploy keys, and tick Allow write access. **Test** then tries the connection, and **Send main to GitHub** releases a
version. To start a project from GitHub, type `example/shop` as its Git folder under Add a project: Jobs copies the
repository into `~/.local/share/jobs/repositories` and connects it. A private repository needs the key first; the
message says which key to add. Any other Git server works the same way with its SSH address.

`release` is for the administrator only. It refuses a branch whose tip has not passed the current checks, and a version
whose tag exists. It adds an annotated tag and pushes the branch and the tag with ordinary `git push`, never forced; if the
push fails, it removes the tag again, so you can repeat the command. The server needs its own access to GitHub for this,
such as a deploy key with write access for the Linux account that runs Jobs. The administrator sets that up; Jobs keeps no
password. `--target` releases another branch and `--remote` sends to another remote.

## Checking and run details

`check --folder` never commits or stages anything in the checkout, and refuses to answer if a file changes while it runs.
The same inputs return the existing run; `--rerun` makes a new attempt.
`check --json` and `status --json` print:

| Field | Meaning |
|---|---|
| `run_id`, `project`, `target`, `started` | Which run this is and when it began, in UTC |
| `base`, `head`, `tree` | Full IDs of the target commit, the proposed commit and the combined files (`tree` is null on conflict) |
| `state` | `running`, `finished`, `conflict` or `blocked` |
| `reason` | Why a run was blocked or interrupted, otherwise an empty string |
| `conflicts` | List of conflicted paths |
| `checks` | List of `{name, outcome, reason, seconds, log}`; `outcome` is `pass`, `fail` or `inconclusive` |
| `stale` | Reasons this result no longer describes the current inputs; empty when current |
| `superseded` | True if a later attempt exists for the same inputs |
| `verified` | True only if finished, current, not superseded, and every required check passed |

- **pass**: exit code 0, and the report has at least one test, no failure, no error, no disallowed skip and every required test.
- **fail**: the report shows a failure or error.
- **inconclusive**: anything else. No report, crash, timeout, out of memory, missing tool, no tests, broken sandbox.
- **blocked**: unrelated histories, submodules, or a policy with no checks. No check ran.

A result becomes **stale** when the target branch, policy, trusted files, `read_only` folders or runner (Jobs itself or system packages) changes.

## Policy

The policy says what must pass. Keep it outside the repository being checked, so a change cannot edit it.

```toml
trusted_dir = "trusted"        # optional, relative to this file; copied over the combined code before checks run
read_only = ["/srv/venvs/shop"]  # optional; folders such as a virtual environment, visible at the same path
approvals = 0                  # optional; people who must approve each change before export or pull-request
test_after_submit = true       # optional; start a combine by itself after each push or submit
land = false                   # optional; true moves the target branch forward to a tested and approved result

[[checks]]
name = "unit"                  # letters, digits, dash, underscore
command = ["python3", "/jobs/unittest_junit.py", "test_*.py"]
timeout_seconds = 60           # optional, default 300
memory_mb = 512                # optional, default 1024; also bounds temporary files
processes = 128                # optional, default 256
cpu_percent = 100              # optional, default 100
allow_skips = false            # optional; by default any skipped test makes the result inconclusive
required_tests = ["test_stock.StockTests.test_shortage"]   # optional: "classname.name" entries that must run
inputs = ["src/stock", "tests/stock"]   # optional: everything this check reads; see below
```

Each check must write a JUnit XML report to `/report.xml`. With pytest in a virtual environment, use
`["/srv/venvs/shop/bin/python", "-m", "pytest", "--junitxml=/report.xml"]`. For standard `unittest`, use the supplied
`/jobs/unittest_junit.py PATTERN`. Tests marked as expected failures count as skipped,
and so do test files it cannot reach because their folder has no `__init__.py`.

**Checks that run only when their files change.** A check with `inputs` passes again without running while every listed file
and folder is the same as in an earlier pass of that project, and the policy and runner are the same too. Its result then says
"reused from run N", and `jobs log` shows that run's log. Split a slow suite into checks by area, for example one per
Ignition project folder or PLC program, and list for each what it reads: the area, its tests and anything shared. A check
without `inputs` reads everything and always runs. Jobs cannot see what a check really reads, so list too much rather than
too little. A failure is never reused.

**Projects do not wait for each other.** Each project has its own queue: its checks and combines run one at a time, while
other projects test at the same time. Each running check still has its own limits above, so set them so that a few projects
fit on the machine together.

## Working with coding agents

Jobs works with any agent that can run a command, such as Claude Code, Codex, Cursor or Gemini CLI. Give it the text of
[AGENT-GUIDE.md](AGENT-GUIDE.md), the full path of `bin/jobs`, the project name and a name for its change:

> Follow AGENT-GUIDE.md. `jobs` is /home/ana/jobs/bin/jobs, PROJECT is shop and CHANGE is fix-total. Your task: ...

Start one agent per change, each in the folder that `jobs start` prints. Tools can read `changes`, `submit`, `combine`,
`check` and `status` with `--json`. `submit --json` prints `{name, version, warnings}` and `changes --json` a list of
`{name, owner, target, submitted, folder, outcome, reason, approved_by}`. `submitted` is the full ID of the submitted version
or null. `outcome` and `reason` are the latest result for that version, as in `combine`.
`outcome` is null until it is tested, and `untested` if the tests could not be used, for example because the target itself fails.
`approved_by` lists who approved that version. `folder` is null for work from another computer.

## Showing results in Plane

Fill in Plane on the settings page: its address (https), the workspace and an API key, which Plane makes under Profile
settings, API tokens. The key is saved for the Jobs account only and never shown again. **Test** checks all three.

Then name a change after its work item, such as `proj-12-new-header` for PROJ-12. Each time its state changes, Jobs
updates one comment on that work item: submitted, included, failed, conflict, landed, who approved it, and a link to it.
Jobs only writes to Plane and never takes a result from it. If Plane cannot be reached, the activity list says so.

`jobs plane RUN WORK_ITEM` shows one run on a work item by hand. Running it again updates that comment, also after a lost
reply. The settings are kept in `~/.config/jobs/plane.env`, which must be private (`chmod 600`):

```
PLANE_BASE_URL=https://plane.example.com
PLANE_WORKSPACE_SLUG=my-team
PLANE_API_KEY=...
NGROK_USERNAME=...      # these two only if a web login, such as ngrok's, protects the address
NGROK_PASSWORD=...
```

## Several people on one Jobs

Everyone signs in over SSH with their own key and uses ordinary Git. Only the computer that runs Jobs needs Jobs.

The person who runs that computer is the **administrator**. We suggest a separate Linux account, here called `jobs`:

```
jobs setup                    # opens a page for all of this, and checks that the machine is ready
jobs allow ana ana.pub        # or type it: ana can now sign in, with this key only
jobs grant ana shop           # ana can now use the project shop; `jobs withdraw ana shop` ends it
jobs revoke ana               # no longer; her changes are kept
jobs people                   # who can sign in, and their projects
jobs activity shop            # who started, pushed, undid, dropped, combined or exported what, and when
```

Ana works on her own computer, alone or with agents, in a normal clone. Every change is a branch named `changes/NAME`:

```
git clone ssh://jobs@build-server/shop && cd shop
git switch -c changes/fix-total
git push origin changes/fix-total       # submits it, prints any warnings and starts a test
ssh jobs@build-server changes shop      # the outcome of each change
ssh jobs@build-server log 12 unit       # what the check named unit printed in run 12
ssh jobs@build-server help              # everything else she can do
```

- A new person has no projects. Grant them with `jobs grant`, or tick them on the settings page. To anybody without access,
  a project and its runs look as if they did not exist, over SSH, HTTPS, Git and the review page. After an upgrade from a
  Jobs without this rule, grant everyone their projects once.
- Only the owner of a change, or the administrator, can push to it, undo, update, submit or drop it. Everyone with access to
  the project can read it and build on it under another name.
- Pushing to any other branch is refused. Only the administrator can export a result, open a pull request, change the policy
  or add people.
- A key opens nothing but Jobs: no shell, no file transfer, no tunnels. `jobs allow` adds a line to `~/.ssh/authorized_keys`
  and leaves all other lines alone.
- After `update`, run `git pull`. After `undo`, run `git fetch` and `git reset --hard origin/changes/NAME`. For a target other
  than `main`, first run `ssh jobs@build-server start shop NAME --target BRANCH`.
- Checks wait for each other and run one by one. All other commands can run at the same time.

### Over HTTPS

Where SSH is out of reach, people can use HTTPS instead, with a token as the password. `jobs token ana` prints one and replaces
her earlier one. Jobs keeps only a digest of it, and `jobs revoke ana` ends both her keys and her token.

```
git clone https://jobs.example.com/shop                              # asks for her name and token
curl --fail-with-body -u ana https://jobs.example.com/run -d 'combine shop'    # any command she could give over SSH
```

Jobs still runs no service of its own. nginx starts `jobs web` for each request, through `fcgiwrap` and the files in `web`:

1. Install `nginx` and `fcgiwrap`. Put the full path of `web/jobs.cgi` in place of `PROGRAM` in `web/nginx.conf` and
   `web/jobs-web.service`, and the address of the web server that does the HTTPS in place of `GATEWAY`.
2. Save them as `/etc/nginx/conf.d/jobs.conf`, `/etc/systemd/system/jobs-web.service` and `/etc/systemd/system/jobs-web.socket`.
3. Run `sudo systemctl enable --now jobs-web.socket` and `sudo systemctl restart nginx`.

Requests that did not come through that web server over HTTPS are refused.

## A separate machine

Any 64-bit Linux computer or virtual machine with an SSH server will do. These sizes are our estimates, for ordinary unit tests:

| | Minimum | For a team of about 10, with agents |
|---|---|---|
| Processor | 2 cores | 4 fast cores. Checks run one by one, so fast cores help more than many |
| Memory | 4 GB | 16 GB |
| Free disk | 20 GB | 100 GB on an SSD |
| System | systemd 254+, bubblewrap 0.8+, Git | Ubuntu Server 24.04 LTS |

1. Make a separate Linux account for Jobs, and run `loginctl enable-linger jobs`, so checks also work while nobody is logged in.
2. Reach SSH over your own network or a VPN, never openly from the internet, and allow signing in with keys only. For the internet, use
   [HTTPS](#over-https).
3. Build Jobs there, put your repositories next to it, and keep them up to date with `git pull`.
4. Run `jobs setup`. The page works only on the machine itself. From your own computer, use
   `ssh -L 8737:localhost:8737 jobs@build-server` with your own administrator key, start `jobs setup` there, and open the address it prints.
5. To open that page directly from your own computer at any time, let Jobs keep it open for that one address. It then asks for the
   password in `~/.local/share/jobs/page-password`; any user name will do. Save this as `~/.config/systemd/user/jobs-page.service` with your own
   addresses, then run `systemctl --user enable --now jobs-page`. Use it only inside your own network: the page is not encrypted.

   ```
   [Service]
   ExecStart=%h/jobs/bin/jobs setup --listen 192.168.1.10 --for 192.168.1.20
   Restart=always
   RestartSec=5
   [Install]
   WantedBy=default.target
   ```
6. Back up Jobs every night, as the next section explains.

On Ubuntu 23.10 and later, AppArmor may stop bubblewrap, and every check is then inconclusive. Allow it in
`/etc/apparmor.d/bwrap`, then run `sudo systemctl reload apparmor`:

```
abi <abi/4.0>,
include <tunables/global>
profile bwrap /usr/bin/bwrap flags=(unconfined) {
  userns,
}
```

## Backups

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

To restore on a new computer, first install Jobs as in [A separate machine](#a-separate-machine), with the same Linux account.
Copy the tar file there, then run `jobs restore FILE`. It puts everything back where it was. It refuses to start if Jobs
already holds projects, changes or runs, and it refuses, before changing anything, if a repository, policy file or trusted
folder already exists at its old place. Move or remove those first. Then run `jobs runs PROJECT` to check.

A backup on the same disk does not protect against a broken disk. Keep at least one copy on another computer or on a
disk that is not in this machine. Restore a backup on a spare computer now and then, so that you know it works.

## The sandbox

Checks see the system's `/usr`, the policy's `read_only` folders, a private copy of the combined code in `/work`, and nothing
else: no network, home folder, host environment or other processes. If the sandbox cannot start, the check is inconclusive.
It is never run without one.

## Finding your way around the code

Read from top to bottom; each part uses only parts above it.

| Files in `src` | Their one job |
|---|---|
| `base`, `process` | Text, files, hashes, locks; running other programs |
| `lines` | What changed between two texts |
| `scan`, `blocks` | Divide a source file into functions and other blocks |
| `unite` | **The heart**: unite several edits of one text as a set |
| `tree`, `document`, `plc` | Unite JSON and XML by structure; know Ignition files and PLC code |
| `objects`, `merge` | Read and write Git objects; unite whole projects |
| `repository`, `history` | Every other Git operation; what has not landed yet |
| `links` | What connects two changes that a merge cannot see |
| `policy`, `settings`, `sandbox`, `verdict` | What must pass, running it safely, reading the outcome |
| `store`, `checker` | The SQLite tables; test one version and keep the result |
| `changes`, `combiner` | One person's or agent's work; find the changes that work together |
| `review`, `automatic` | Comments, approvals and differences; testing by itself after a submit |
| `people`, `share`, `gateway` | Who can sign in; Git over SSH and HTTPS; answering one HTTPS request |
| `machine`, `web`, `setup` | Is this computer ready; the page of `jobs setup`, with its looks in `page/setup.html` |
| `pages` | The review pages of `jobs setup`, with their looks in `page/review.html` and `page/style.css` |
| `plane`, `report` | Plane, and printing results |
| `github` | `pull-request`: a run as a branch, and a GitHub pull request made with `gh`; `release` |
| `connect` | Copying a project from GitHub, its own key, where releases go |
| `arguments`, `commands`, `main` | What every command does, and who may use it |

`third_party` holds SQLite (public domain) and nlohmann/json (MIT), unchanged. To support another language, add a line to the
table in `scan.cpp`.

## Ignition and PLC projects

| Files | How edits are united |
|---|---|
| Ignition 8.1 and 8.3: views, tags, resources | By component and key. Scripts inside them count as code |
| Rockwell L5X | By routine and rung |
| TwinCAT, Siemens SCL, other structured text | By block and variable |
| B&R Automation Studio | Structured text, Automation Basic, variables, types and I/O mappings by block. Project and hardware files by name |
| B&R `.dat` files | Line by line only |
| L5K, PLCopen XML, SIMATIC ML, B&R ladder and other drawn programs | Never, if both sides edited the file |

Two checks come with Jobs. They look for broken files and for references to things that do not exist. Use them in a policy:

```
command = ["python3", "/jobs/ignition_junit.py"]             # views, named queries, tags, scripts
command = ["python3", "/jobs/automation_studio_junit.py"]    # files, tasks, outputs used twice, modules, OPC programs
```

Ignition tags need a JSON tag export in the repository; without one that check is inconclusive. Neither check compiles anything
or contacts a gateway or a controller. For B&R, put `Temp/`, `Binaries/`, `Diagnosis/`, `*.isopen` and `*.set` in `.gitignore`.

## Known limits

- Jobs runs as one Linux user. Code *under test* cannot reach Jobs' data, and neither can people who sign in over SSH or HTTPS. Whoever works
  in that Linux account itself is the administrator, and so is an agent that runs there. Their approvals all carry the
  administrator's name, so let agents you do not trust, or that must approve under their own name, use SSH too.
- The author name inside a Git commit is whatever its writer typed. `jobs activity` shows who really pushed it.
- A test runs in the same process as the code it tests, so deliberately hostile code could forge its own report. Review still matters.
- Edits to the same line unite only with at least two unchanged words between them, and `submit` then warns "edits the same
  lines". Closer edits still conflict. Jobs compares text and names; it does not understand code.
- PLC logic is never united word by word. Edits to rungs or lines that name the same tag conflict. L5K, PLCopen XML and
  SIMATIC ML files conflict whenever both sides edit them.
- Ignition 8.1, Ignition 8.3 (a Perspective project), B&R and TIA Portal V21 were tested on copies of real projects. Rockwell,
  TwinCAT and Siemens text exports (SCL, SIMATIC ML) were only tested on written samples.
- TIA Portal projects (`.ap21` and the `PEData.plf` database that holds the blocks) and Studio 5000 `.ACD` files can only be read
  by the vendor's tool. Jobs keeps them, never unites them, and holds every change to them for a person, since it can not see
  whether a safety program changed. Export blocks as SCL or SIMATIC ML, or programs as L5X, to work with them here.
- Safety programs are recognised in L5X files, SIMATIC ML, TwinSAFE files, and B&R's mapp Safety and SafeDESIGNER folders and
  safe X20 and X67 modules. The B&R rules come from its naming, not from a real safety project.
- Files that cannot be divided safely, such as ones with unbalanced brackets, are only united line by line.
- Links compare names, so they miss what is decided while running, and now and then warn without need.
- A change folder has no `.git`, so agents use Jobs' commands there instead of Git's.
- A squashed change counts as landed while the target still holds exactly its edits. After later edits to them, `drop` it.
- Checks run only on the Linux server. Builds and tests that need Windows tools, such as Automation Studio, TIA Portal or
  TwinCAT, can not run in Jobs yet. They will be added once there is a Windows machine for them. Until then, the reviewer
  builds the change on their own PC before approving. Each passed run is offered as a read-only branch `runs/N` with exactly
  the files it tested, so the reviewer builds what Jobs combined (`git fetch origin runs/N`). The latest 30 are kept.
- Submodules are refused, and Git LFS files appear as pointers.
- Data lives in `$JOBS_HOME`, default `~/.local/share/jobs`. Nothing is deleted for you.

## Tests

```
build/unit_tests && build/plant_tests          # the rules, in a second; plant means Ignition and PLC
python3 -m unittest discover -s acceptance     # the whole program, about half a minute
build/replay PATH_TO_A_REPOSITORY              # redo its real merges and compare with Git
```

After changing the code, also run them with memory checks. C++ mistakes can stay invisible in the normal build:

```
cmake -S . -B build-checked -DCHECK_MEMORY=ON && cmake --build build-checked -j
export ASAN_OPTIONS=detect_leaks=0
build-checked/unit_tests && build-checked/plant_tests && JOBS_PROGRAM=$PWD/bin/jobs-checked python3 -m unittest discover -s acceptance
```

## Status

This is a first working version, so keep your own backups and review what it combines. Bug reports with a small example are the
most useful help. Changes should stay short and readable: functions up to 40 lines, files up to 300, and a test for each rule.
