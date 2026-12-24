---
name: set-up-jobs
description: Set up Jobs and start a project with it, step by step. Use when someone wants to install Jobs on a computer or server, connect their computer to a Jobs server that already runs, add a Git repository as a project, write its tests file (policy), invite a colleague, or make a first change with Jobs.
---

# Set up Jobs

Jobs lets several people and AI agents change one Git repository at the same time, and tells which changes work together.
Lead the person from nothing to a first change that is `included`. They may never have used a terminal.

Rules:
- Do the work yourself and say in one plain sentence what each step achieved. Do not hand over lists of commands.
- Ask only what you can not find out. Look at the computer and the repository first.
- Before anything with `sudo`, show the exact command and ask the person to run it in their own terminal.
- Never show, read aloud or copy a private key, token or password. Files ending in `.pub` are fine.
- Never overwrite a key, an SSH setting or an existing `~/.local/share/jobs`. Look first.
- Shells have a command of their own called `jobs`. So always run the program by its full path, `.../bin/jobs`; below, `jobs` means that.
- After each step do its **Check**. If that fails, stop and solve it. Never claim a pass that Jobs did not print.

## 1. Which situation is it?

Ask one question: "Does your team already have a Jobs server, or shall I set Jobs up on this computer?"

| Situation | Do |
|---|---|
| There is a server | Part A, then D |
| This computer, for one person and their agents | Parts B, C and D |
| This computer becomes the server for a team | Parts B, C and E, then A and D for each person |

## A. Connect to a Jobs server

Works on Linux, macOS, and Windows with Git Bash. Jobs itself is not needed here, only Git and SSH. Ask for the server's address,
its account (usually `jobs`), the project name, and the name the person wants to be known by (lower case, no spaces).

1. If `~/.ssh/jobs_work` does not exist: `ssh-keygen -t ed25519 -f ~/.ssh/jobs_work -C NAME`. The person types a passphrase, or
   leaves it empty, in their own terminal.
2. If `~/.ssh/config` has no `Host jobs-server`, add this to its end:
   ```
   Host jobs-server
       HostName ADDRESS
       User ACCOUNT
       IdentityFile ~/.ssh/jobs_work
       IdentitiesOnly yes
   ```
3. Show the line in `~/.ssh/jobs_work.pub`. The person sends it with their name to the administrator, who adds both under People on
   the configuration page and ticks the projects the person may use. Wait until that is done.
4. The first connection shows the server's fingerprint. The person compares it with the administrator before answering yes.

**Check:** `ssh jobs-server changes PROJECT` answers without an error. "Permission denied" means that the key is not added yet;
"there is no project" means that the project is not ticked for this person yet. `ssh jobs-server page` prints a personal link to
the review pages, valid for 12 hours, which the person keeps to themselves.

## B. Install Jobs

Needs Linux with systemd 254+, bubblewrap 0.8+ and Git. On Windows, use a Linux machine or server instead.

1. Look: `systemctl --version`, `bwrap --version`, `git --version`, `g++ --version` (13 or later), `cmake --version`.
2. What is missing, the person installs. On Ubuntu or Debian:
   `sudo apt install git bubblewrap g++ cmake zlib1g-dev libssl-dev libexpat1-dev`
3. Go to the folder with Jobs' source code. It is the one that contains the `.claude` folder
   with this skill. Otherwise ask where it is.
   Build it: `cmake -S . -B build && cmake --build build -j`. This makes `bin/jobs`.
4. So that the person can type just `jobs`, add `alias jobs='FULL_PATH/bin/jobs'` to their `~/.bashrc` or `~/.zshrc`, unless it is there.
   It works in terminals they open from then on. Tell them you did this.

**Check:** `build/unit_tests` exits with 0, and part C ends with a passed test. If the check there says that the sandbox
does not work on Ubuntu 23.10 or later, AppArmor blocks bubblewrap. The section "A separate machine" in `README.md` has the profile.
The person saves it as `/etc/apparmor.d/bwrap` and runs `sudo systemctl reload apparmor`. Never look for a way around the sandbox.

## C. Add a project

A project is one Git repository. You need its folder, a short name, and the tests that must pass.

1. If the code is not on this computer yet, `git clone` it to a folder that stays. Find its main branch with
   `git -C FOLDER branch --show-current`. If that is not `main`, add `--target BRANCH` to `start`, `check` and `combine`.
2. Find out how its tests are run: look at its README, `pyproject.toml`, `package.json`, `CMakeLists.txt` and CI files. Run them once
   in a copy of the repository, to see that they pass before Jobs is involved.
3. `mkdir -p ~/.config/jobs`, then write the tests file as `~/.config/jobs/NAME.toml`, never inside the repository, where a change could alter it:
   ```toml
   # read_only = ["/home/ana/venvs/shop"]    # folders outside /usr that the tests need
   [[checks]]
   name = "unit"
   command = ["python3", "/jobs/unittest_junit.py", "test_*.py"]
   timeout_seconds = 120
   ```
   Each check must write a JUnit report to `/report.xml`. It has no internet, no home folder and sees only `/usr`, the code in `/work`
   and the `read_only` folders.

   | Tests | `command` |
   |---|---|
   | Python unittest | `["python3", "/jobs/unittest_junit.py", "test_*.py"]` |
   | pytest | `["VENV/bin/python", "-m", "pytest", "--junitxml=/report.xml"]`, with VENV in `read_only` |
   | Node 20 or later | `["node", "--test", "--test-reporter=junit", "--test-reporter-destination=/report.xml"]` |
   | CMake | `["sh", "-c", "cmake -S . -B b && cmake --build b -j4 && ctest --test-dir b --output-junit /work/r.xml; s=$?; cat r.xml > /report.xml; exit $s"]` |
   | Ignition files | `["python3", "/jobs/ignition_junit.py"]`, needs a JSON tag export in the repository |
   | B&R Automation Studio files | `["python3", "/jobs/automation_studio_junit.py"]` |

   A program that is installed in a home folder, such as Node through nvm, does not work by its short name. Put its folder in
   `read_only` and its real path (`readlink -f "$(command -v node)"`) in `command`.
   If the repository has no tests, say plainly that Jobs can then prove nothing. Offer to write one small real test first.
4. `jobs register NAME FOLDER --policy ~/.config/jobs/NAME.toml`

**Check:** `jobs check NAME main --target main`, with the real name of the main branch, prints `VERIFIED`. If not, read `jobs log RUN CHECK`
and correct the tests file. Do not weaken a test to get a pass.

## D. Make a first change together

Let the person choose something small and real, such as one line in the README.

On the computer that runs Jobs:
1. `jobs start NAME first-change` prints a folder. Add `--target BRANCH` if the main branch is not `main`. Make the edit there.
2. `jobs submit NAME first-change`. Testing starts by itself.

From another computer:
1. `git clone jobs-server:NAME`, then `git switch -c changes/first-change-PERSON` in it. Make the edit and commit it.
2. `git push origin changes/first-change-PERSON`. This submits it, and testing starts by itself.

**Check:** `jobs changes NAME` (or `ssh jobs-server changes NAME`) shows `included` after a while. For `failed`, read the log of the run
it names. For `untested`, the main branch fails by itself: go back to part C.

Nothing in the main branch has changed, unless the project's tests file says `land = true`: then main moves forward by itself once the
result passes and has its approvals. Otherwise only the administrator publishes, with `jobs export RUN BRANCH`, and only if the person asks.
End by naming the two things to read next: `docs/Getting-the-best-out-of-Jobs.md` for the person, `AGENT-GUIDE.md` for their agents.

## E. Make it a server for a team

Do this on Linux that stays on, such as Ubuntu Server 24.04, in an account of its own named `jobs`, without `sudo` rights. The section
"A separate machine" in `README.md` has the sizes and all steps. In short:

1. The person runs with `sudo`: create the account, `loginctl enable-linger jobs`, and install an SSH server that accepts keys only.
2. Do parts B and C in that account, with the repositories in `/home/jobs/repositories`.
3. Keep the configuration page open for the administrator's computer with the service from step 5 of that README section. It is not
   encrypted, so only inside the own network. The administrator reads the password; you do not.
4. Add each person under People with their name and `.pub` line, and tick the projects they may use. They see no others.
5. Set up a nightly `jobs backup` to **another** computer, as the section "Backups" in `README.md` shows. Ask which computer.
6. If the team wants the server to be the everyday home of the code, add `land = true` and `approvals = 1` to each tests file,
   and use `jobs release PROJECT VERSION` to send major versions to GitHub.

**Check:** a second person completes parts A and D from their own computer.
