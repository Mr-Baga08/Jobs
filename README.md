<div align="center">
  <img src="docs/logo.svg" alt="Jobs" width="160">
</div>

# Jobs

Jobs is a self-hosted Git server that tests changes from people and coding agents together, and merges only the ones that
pass together.

## The problem it solves

Two changes can each pass their tests and still break the code when they are merged. Say Ana renames `total()` to
`order_total()` and updates every caller, while an agent adds a new report that calls `total()`. Both branches are green
on their own. Merged, the report fails.

Jobs merges every submitted change into one candidate and runs your tests on that. If the tests fail, it splits the changes
in halves until it finds the ones that break something, sets those aside and lets the rest go ahead. You find out before
anything reaches the main branch, and the person who broke it gets the run and the log.

It works with ordinary Git. People clone from Jobs, commit on a branch named `changes/NAME` and push. Agents do the same,
using only Git and a shell.

![A change page in Jobs: its state, the next step, its difference and the review box](docs/change-page.png)

## What works today

- Where two changes edit the same file, Jobs merges them function by function in Python, C, C++, C#, Java, JavaScript,
  TypeScript, Go, Rust, PHP and PLC structured text. Other text files are merged line by line, as Git does.
- Ignition 8.1 and 8.3 projects, Rockwell L5X, TwinCAT and B&R Automation Studio files are merged by component, rung or
  block. Logic that names the same PLC tag is a conflict, even where Git would merge it.
- A change to a PLC safety program is held for a qualified person and never merged automatically.
- Checks run in a sandbox with no network and limits on time, memory and processes. Each check writes a JUnit report.
  Two checks come with Jobs: one for Ignition projects and one for B&R projects. They find broken files and missing
  references. They do not compile or simulate anything.
- People review on web pages or with commands: comments, approvals, logs. Nobody can approve their own change.
- With `land = true`, an approved change that passed lands on the main branch as one commit. GitHub, or another server,
  then only receives the versions you release.
- People sign in with an SSH key, with a token over HTTPS, or with a company Zoho account.

What it does not do: it does not write tests for you, and it cannot tell that a PLC program runs on a controller. Checks
run only on Linux, so builds that need Windows tools, such as TIA Portal or Automation Studio, are done by the reviewer on
their own computer. See [Ignition and PLC projects](docs/ignition-and-plc.md) before using it on PLC code.

## Install

Jobs runs on Linux with systemd 254 or later, Git and bubblewrap 0.8 or later. Building it needs g++ 13 or later:

```
sudo apt install g++ cmake zlib1g-dev libssl-dev libexpat1-dev bubblewrap git
cmake -S . -B build && cmake --build build -j       # creates bin/jobs
```

Your shell has its own command called `jobs`, so use the full path of `bin/jobs`, or add an alias such as
`alias jobs="$PWD/bin/jobs"` to `~/.bashrc`.

Register a repository with a policy that says which tests must pass:

```
cp policies/example.toml ~/shop.toml                      # edit the check command for your tests
bin/jobs register shop ~/code/shop --policy ~/shop.toml
bin/jobs setup                                            # a page to check the machine and add people
```

For a server that a team uses, with HTTPS and sign-in, read [Running Jobs for a team](docs/server.md).

## A first change

From your own computer, with the address of the Jobs server and a project you were given:

```
git clone jobs@build-server:shop
cd shop
git switch -c changes/fix-total
git commit -am "Handle empty orders"
git push -u origin changes/fix-total
```

The push prints any warnings about other changes that touch what you changed and, when the review pages are open, a link
to the change page. Jobs then tests the change together with all other submitted changes. To follow it:

```
ssh jobs@build-server changes shop       # the state of each change: included, failed, conflict, landed
ssh jobs@build-server log 12 unit        # what the check named unit printed in run 12
ssh jobs@build-server page               # a sign-in link for the web pages
```

If the state is `conflict`, run `ssh jobs@build-server update shop fix-total`, then `git pull --ff-only`. Fix the
lines between `<<<<<<<` and `>>>>>>>`, commit and push again.

These commands are the same in macOS Terminal and in Windows PowerShell with Git for Windows. For coding agents, give
them [AGENT-GUIDE.md](AGENT-GUIDE.md).

## Documentation

- [Getting the best out of Jobs](docs/Getting-the-best-out-of-Jobs.md): habits that work, for people and agents
- [Commands](docs/commands.md): every command, exit codes and JSON output
- [Policy and checks](docs/policy.md): what must pass, limits, the sandbox
- [How combining, approval and landing work](docs/combining.md)
- [Running Jobs for a team](docs/server.md): accounts, SSH, HTTPS, the review pages, Zoho sign-in, Plane
- [Backups](docs/backups.md)
- [Ignition and PLC projects](docs/ignition-and-plc.md)
- [Known limits](docs/limits.md)
- [Contributing](docs/contributing.md): the code, the tests, the style

## Limits that matter

- Jobs runs as one Linux account. Whoever works in that account is the administrator.
- A test runs in the same process as the code it tests, so hostile code could forge its own report. Review still matters.
- When two changes conflict, the one submitted first stays and the other is set aside, so the order of submits decides
  which one goes ahead.
- Jobs compares text and names. It does not understand code, so it can miss what is decided while the program runs.
- Submodules are refused, and Git LFS files appear as pointers.

## Status

This is an early version. It has been tested on sample and copied projects, but not yet used by a team. Keep your own
backups and review what it merges.

To report a bug, open an issue with the commands you ran, what you expected and what happened. A small repository that
shows the problem helps most. Say which commit of Jobs you built.

## License

Apache License 2.0, in [LICENSE](LICENSE). `third_party` holds SQLite (public domain) and nlohmann/json (MIT).
