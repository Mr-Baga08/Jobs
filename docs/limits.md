# Known limits

For Ignition and PLC projects, see also [Ignition and PLC projects](ignition-and-plc.md#limits).

- Jobs runs as one Linux user. Code *under test* cannot reach Jobs' data, and neither can people who sign in over SSH or HTTPS. Whoever works
  in that Linux account itself is the administrator, and so is an agent that runs there. Their approvals all carry the
  administrator's name, so let agents you do not trust, or that must approve under their own name, use SSH too.
- The author name inside a Git commit is whatever its writer typed. `jobs activity` shows who really pushed it.
- A test runs in the same process as the code it tests, so deliberately hostile code could forge its own report. Review still matters.
- Edits to the same line unite only with at least two unchanged words between them, and `submit` then warns "edits the same
  lines". Closer edits still conflict. Jobs compares text and names; it does not understand code.
- Files that cannot be divided safely, such as ones with unbalanced brackets, are only united line by line.
- Links compare names, so they miss what is decided while running, and now and then warn without need.
- A change folder has no `.git`, so agents use Jobs' commands there instead of Git's.
- A squashed change counts as landed while the target still holds exactly its edits. After later edits to them, `drop` it.
- Submodules are refused, and Git LFS files appear as pointers.
- Data lives in `$JOBS_HOME`, default `~/.local/share/jobs`. Nothing is deleted for you.
