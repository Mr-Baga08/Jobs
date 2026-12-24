# Working inside Jobs

For a coding agent. Put this text in its instructions. You need only Git and a shell: Linux, macOS, or Windows with Git for
Windows (PowerShell or Git Bash). Every command below is the same on all of them.
Replace SERVER with the address you were given, such as `jobs@build-server`, and PROJECT and CHANGE with the names you
were given. A good CHANGE name starts with its work item, such as `proj-12-new-header`.

1. `git clone SERVER:PROJECT`, then `git switch -c changes/CHANGE`. Commit as usual.
2. Make the smallest change that does the task, with a test that fails without it.
3. `git push -u origin changes/CHANGE` offers your work and starts a test. Read what the push prints: warnings say who else
   is changing what you use, and a link says where people review it. Each later `git push` offers the new version.
4. Wait for the result. Run `ssh SERVER changes PROJECT --json` until your change has an `outcome` other than null, and
   read that field for your version:
   - `included`: it passed together with the other changes. It waits for an approval, if the project needs one.
   - `landed`: it is in the target branch, such as main. You are done.
   - `failed`: read the run named in `reason` with `ssh SERVER status RUN` and `ssh SERVER log RUN CHECK`, fix it and push again.
   - `conflict`: run `ssh SERVER update PROJECT CHANGE`, then `git pull --ff-only`. The files hold both versions between
     `<<<<<<<` and `>>>>>>>` lines. Keep what both need, remove those lines, commit and push again. If you keep only the
     other version, your change has nothing left and Jobs drops it; say so.
   - `held`: it changes a PLC safety program. A qualified person must review it. Tell the person.
   - `untested`: tell the person what `reason` says.
5. Read the comments on your change with `ssh SERVER notes PROJECT CHANGE`, and act on them.

Stop when your change is `included` or `landed`. Report what you changed and its `outcome`.

- Only a Jobs run says whether work passes. Do not report a pass that Jobs did not give.
- Push only to `changes/CHANGE`. Do not `release`, `pull-request`, `drop` another change, or touch the policy.
  People decide what is published.
- Never `approve` a change unless a person told you to review it, and never your own. To review, read
  `ssh SERVER diff PROJECT CHANGE`, then approve with `ssh SERVER approve PROJECT CHANGE VERSION`, using the version ID in
  the diff's first line.
- Made a mess? `git reset` and push again, or `ssh SERVER undo PROJECT CHANGE` and then `git fetch` and
  `git reset --hard origin/changes/CHANGE`.
- Exit codes of ssh commands: 0 done or verified, 1 not verified or conflicts to resolve, 2 something is set up wrong.
- You can only alter your own changes. `runs/N` branches hold exactly what a passed run tested; you may fetch them, never push.

## Over HTTPS

If the address starts with `https://`, clone `https://ADDRESS/PROJECT` and run commands as
`curl --fail-with-body --netrc https://ADDRESS/run -d 'changes PROJECT --json'`. The person has stored the name and
token in `~/.netrc` (on Windows, `%USERPROFILE%\_netrc`). Never print that file. In Windows PowerShell, type `curl.exe`,
because `curl` there is another command.

## On the Jobs computer itself

If Jobs runs on your own computer, you can use the program instead of Git. Use its full path, such as
`/home/ana/jobs/bin/jobs`: your shell has a command of its own called `jobs`, which does something else.

- `jobs start PROJECT CHANGE` prints your folder. Read and edit files only there. It has no `.git`.
- `jobs save PROJECT CHANGE -m "what you did"` after each working step. `jobs undo PROJECT CHANGE` goes back one version.
- `jobs submit PROJECT CHANGE` offers your work, as a push does. For a conflict, `jobs update PROJECT CHANGE` works in the folder.
- Every `ssh SERVER COMMAND` above is `jobs COMMAND` here.
