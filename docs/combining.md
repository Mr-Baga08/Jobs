# How combining, approval and landing work

## Combining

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

## Approval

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

