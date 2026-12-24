# Ignition and PLC projects

**Before anything goes live, try the result on a test gateway or controller. Jobs cannot tell you that a PLC program runs.**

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

## Limits

- PLC logic is never united word by word. Edits to rungs or lines that name the same tag conflict. L5K, PLCopen XML and
  SIMATIC ML files conflict whenever both sides edit them.
- Ignition 8.1, Ignition 8.3 (a Perspective project), B&R and TIA Portal V21 were tested on copies of real projects. Rockwell,
  TwinCAT and Siemens text exports (SCL, SIMATIC ML) were only tested on written samples.
- TIA Portal projects (`.ap21` and the `PEData.plf` database that holds the blocks) and Studio 5000 `.ACD` files can only be read
  by the vendor's tool. Jobs keeps them, never unites them, and holds every change to them for a person, since it can not see
  whether a safety program changed. Export blocks as SCL or SIMATIC ML, or programs as L5X, to work with them here.
- Safety programs are recognised in L5X files, SIMATIC ML, TwinSAFE files, and B&R's mapp Safety and SafeDESIGNER folders and
  safe X20 and X67 modules. The B&R rules come from its naming, not from a real safety project.
- Checks run only on the Linux server. Builds and tests that need Windows tools, such as Automation Studio, TIA Portal or
  TwinCAT, can not run in Jobs yet. They will be added once there is a Windows machine for them. Until then, the reviewer
  builds the change on their own PC before approving. Each passed run is offered as a read-only branch `runs/N` with exactly
  the files it tested, so the reviewer builds what Jobs combined (`git fetch origin runs/N`). The latest 30 are kept.
