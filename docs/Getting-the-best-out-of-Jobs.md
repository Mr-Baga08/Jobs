# Getting the best out of Jobs

This guide covers habits and judgment for the person who uses Jobs every day. For commands, see the README.

In these examples `build-server` is the name of your Jobs server. No access yet? Ask Claude Code to use the skill `set-up-jobs`.
Commands without `ssh` run on the server. There, `jobs` stands for the full path of the program, such as `jobs/bin/jobs`.

## 1. The idea in three sentences

You decide what to do and what gets published. Agents and people do the work side by side, each in its own change.
Tests decide what works together.

## 2. A good day with Jobs

Two tasks for the project `shop` today: round order totals to cents, and add an order report. One agent gets each task.
First, a clone of the repository:

```bash
git clone ssh://jobs@build-server/shop
```

```bash
cd shop
```

```bash
git switch -c changes/fix-total
```

The first agent works in this clone. It adds a test, changes `total()`, and commits:

```bash
git add -A && git commit -m "Round order totals to cents"
```

Then it pushes:

```bash
git push origin changes/fix-total
```

Jobs prints any warnings and starts a test. The second agent gets its own clone:

```bash
git clone ssh://jobs@build-server/shop shop-report
```

```bash
git -C shop-report switch -c changes/add-report
```

```bash
git -C shop-report add -A && git -C shop-report commit -m "Add order report"
```

```bash
git -C shop-report push origin changes/add-report
```

Now you look at the outcome of both changes:

```bash
ssh jobs@build-server changes shop
```

When both say `included`, they pass together. Find the number of the run:

```bash
ssh jobs@build-server runs shop
```

The administrator publishes it, on the server itself:

```bash
jobs export 4 ready-to-merge
```

Jobs creates the branch `ready-to-merge` and touches neither `main` nor your checkout. Fetch it:

```bash
git fetch origin
```

## 3. Split the work well

- **One change per task.** A change should do one thing and fit in a few functions. If you cannot describe it in one
  sentence, split it.
- **Different functions are safe.** Edits to different functions in one file unite cleanly, even when two people edit them at once.
- **The same line is not.** Say one change rounds the total and another makes it a whole number. The first one submitted
  stays, and the second is marked `conflict`.
- **Build on another change only when you need it.** Use `jobs update PROJECT CHANGE --with OTHER` for that. Jobs then works out
  which edits are yours. If they make sense alone, they land alone, and `reason` says `without NAME`.
- **Two tasks that must change the same function** should not run in parallel. Let the first one land, pull the new `main`,
  and start the second one from there. Or give both to one agent, one after the other.

## 4. Give an agent a good task

A poor instruction:

> Improve the order code and make it faster.

A good instruction names the goal, the limits and the test that proves it:

> Follow AGENT-GUIDE.md. PROJECT is shop and CHANGE is fix-total.
> Goal: `total()` in `shop.py` returns the sum rounded to two decimals.
> Limits: change only `total()` and its tests in `test_shop.py`. Do not touch `label()`, the policy or other changes.
> Proof: add `test_total_rounds_to_cents` first and show that it fails. Then make it pass, and run the unit tests before submitting.

An agent that signs in with your key counts as you, so somebody else has to approve its work.

Paste the text of `AGENT-GUIDE.md` into its instructions, with the project name, change name and server address.

## 5. Your tests are the product

- **Test first what would hurt most.** Start with money, stock, permissions and anything that already broke once.
- **One test per bug.** When something breaks, write a test that fails on the broken version, then fix it. The test stays.
- **Keep them fast.** Each project runs one check at a time, so a slow check delays every change in that project.
- **Use `required_tests`.** Name the tests that must run, as `test_shop.ShopTests.test_total_rounds_to_cents`. Without it, a
  change could delete a test and still pass.
- **Allow no skips.** Keep `allow_skips = false`. A skipped test makes the result `inconclusive`, so nobody can hide a gap.
  Expected failures count as skips too.

## 6. Read results

Run `ssh jobs@build-server changes shop` to see the outcome of each change. Outcomes mean:

| Outcome | What it means | What you do |
|---|---|---|
| `included` | Its edits pass together with the other included changes | Nothing. It is ready to export with the others |
| `conflict` | Its edits clash with another change or with the target, and Jobs cannot combine them | Run `update` with the other change, or with the target. Keep what both changes need, remove the markers, and submit again |
| `failed` | At least one test fails with this change in place | Read the reason, fix the code, and submit again |
| `held` | It touches a PLC safety program, which Jobs never combines | Give it to a qualified person. Do not force it through |
| `untested` | Jobs could not test it, usually because `main` fails on its own | Fix `main` first. A change that repairs `main` can still pass |

For a failed change, the `reason` column names the run, such as `see run 3`:

```bash
ssh jobs@build-server status 3
```

shows what that run means now. To see what a check printed, use:

```bash
ssh jobs@build-server log 3 unit
```

## 7. Review what matters

Tests cannot see intent. Read the diff yourself, looking for permissions, data loss and scope creep.

1. Read the differences: `ssh jobs@build-server diff shop fix-total`. The first line gives the full version ID.
2. Leave a comment if something needs to change: `ssh jobs@build-server comment shop fix-total Please add a test for zero`.
3. Approve exactly the version you read: `ssh jobs@build-server approve shop fix-total VERSION`.

An approval counts for one version only, and nobody can approve their own change.

Set the number of approvals in the policy file, outside the repository:

```toml
approvals = 1
```

Use `approvals = 1` for ordinary code a colleague reviews, and `approvals = 2` where a mistake costs money or data. With that
setting, `export` and `pull-request` refuse a run until enough different people have approved every included change.

## 8. Publish

If the tests file says `land = true`, you do nothing here: main on the server moves forward by itself once a combined result
passes and has its approvals, and a held safety change never goes with it. The administrator sends major versions to GitHub with
`jobs release PROJECT VERSION`. The rest of this section is for projects without `land`.

Only the administrator exports a run or opens a pull request, on the server itself. A run becomes a branch, and you read it
before it goes anywhere:

```bash
jobs export 4 ready-to-merge
```

`pull-request` does the same and then opens a GitHub pull request, using `gh`. Read the branch and merge it with your usual tool.

## 9. Ignition and PLC work

- Ignition files combine by component and key, Rockwell files by routine and rung, and TwinCAT by block.
- Logic that names the same tag conflicts, even when the text would merge in Git. Decide with the people involved which rung wins.
- A safety program is held and never combined. A qualified person reviews and merges it.
- The shipped checks look for broken files and missing references. They compile nothing and contact no gateway or controller.
  Ignition tag checks need a JSON tag export in the repository.
- Before anything goes live, try the result on a test gateway or controller. Jobs cannot tell you the program runs.
- Jobs can not build with Windows tools yet, such as Automation Studio, TIA Portal or TwinCAT. Set `approvals = 1` for PLC
  projects, and let the reviewer build the change on their own PC, with the tool version the project uses, before approving.
  The page of each passed run shows how to fetch exactly the files Jobs tested, with every change combined:
  `git fetch origin runs/N`, then `git switch --detach FETCH_HEAD`. Open that in the tool and build it. Nobody can push to
  `runs/N`, and Jobs keeps the latest 30 for each project.
- Only Ignition 8.1, Ignition 8.3 and B&R were tested on copies of real projects. Rockwell, TwinCAT and Siemens text exports were
  tested on samples. TIA Portal and Studio 5000 project files are binary: every change to them waits for a person.

## 10. Habits that go wrong

| Instead of | Do |
|---|---|
| Giving one agent three tasks | Give each change one task, so you can judge or drop it alone |
| Trusting a green result without reading the diff | Read the diff, because tests cannot see intent |
| Writing the test after the fix | Write it first and watch it fail |
| Leaving a conflict for later | Update the change, keep what both need, and submit the same day |
| Approving a version you have not read | Read `diff` and approve the full version ID |
| Skipping a test to get a green result | Fix or remove the test openly. A skip makes the result inconclusive |
| Adding one slow test to every check | Keep unit checks fast, and move slow tests to their own check |

## 11. A one-page weekly routine for the administrator

1. **Update the repositories.** In each repository folder on the server, run `git pull`. Do this also whenever something was
   merged elsewhere, such as on GitHub, or people will work on old code.
2. **Look at old changes.** Run `jobs changes shop`. Ask the owner of any change that has sat for weeks whether it still matters.
   Only then run `jobs drop shop CHANGE`. Drop deletes the change's folder, so copy anything you want to keep first.
3. **Back up the data.** Copy `~/.local/share/jobs` and the repositories nightly, and test a restore monthly.
4. **Look at the activity.** Run `jobs activity shop`. Look for pushes, drops and exports nobody expected.
5. **Remove people who left.** Check `jobs people`, then run `jobs revoke PERSON`. Their changes are kept.
