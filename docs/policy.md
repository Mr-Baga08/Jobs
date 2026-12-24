# Policy and checks

## The policy file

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

## The sandbox

Checks see the system's `/usr`, the policy's `read_only` folders, a private copy of the combined code in `/work`, and nothing
else: no network, home folder, host environment or other processes. If the sandbox cannot start, the check is inconclusive.
It is never run without one.

