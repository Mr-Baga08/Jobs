# Contributing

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

## Style

Changes should stay short and readable: functions up to 40 lines, files up to 300, at most three levels of nesting, and a test for each rule.
