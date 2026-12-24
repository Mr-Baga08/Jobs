# Commands

Every command, its options and its JSON output. On the Jobs computer, type `jobs COMMAND`. From another computer, type `ssh jobs@build-server COMMAND`.

## A working day on the Jobs computer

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

## Working with coding agents

Jobs works with any agent that can run a command, such as Claude Code, Codex, Cursor or Gemini CLI. Give it the text of
[AGENT-GUIDE.md](../AGENT-GUIDE.md), the full path of `bin/jobs`, the project name and a name for its change:

> Follow AGENT-GUIDE.md. `jobs` is /home/ana/jobs/bin/jobs, PROJECT is shop and CHANGE is fix-total. Your task: ...

Start one agent per change, each in the folder that `jobs start` prints. Tools can read `changes`, `submit`, `combine`,
`check` and `status` with `--json`. `submit --json` prints `{name, version, warnings}` and `changes --json` a list of
`{name, owner, target, submitted, folder, outcome, reason, approved_by}`. `submitted` is the full ID of the submitted version
or null. `outcome` and `reason` are the latest result for that version, as in `combine`.
`outcome` is null until it is tested, and `untested` if the tests could not be used, for example because the target itself fails.
`approved_by` lists who approved that version. `folder` is null for work from another computer.

