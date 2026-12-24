"""Check every B&R Automation Studio project below the current folder and write /report.xml. Runs inside the sandbox.

It finds project files that cannot be read, files and programs that are listed but missing, tasks that are listed twice or
have no program, two uses of one output, inputs and outputs of missing modules, and OPC tags of missing programs.
It does not compile anything: only Automation Studio can do that.
"""
import collections
import re
import sys
import xml.etree.ElementTree as ElementTree
from pathlib import Path

PROJECT_FILES = {".apj", ".pkg", ".prg", ".lby", ".dob", ".sw", ".hw", ".hwl", ".opct", ".opcm", ".opca", ".opcp"}
MAPPING = re.compile(r"^\s*(::\S+)\s+AT\s+%([IQM])\w*\.\"?([^\".]+)\"?\.([^;]+);", re.MULTILINE)
COMMENT = re.compile(r"\(\*.*?\*\)", re.DOTALL)
DECLARATION = re.compile(rb"<\?AutomationStudio.*?\?>", re.DOTALL)  # some versions write no quotes in it


class Project:
    def __init__(self, folder):
        self.folder = folder
        self.trees, self.unreadable = {}, {}
        for path in sorted([*folder.glob("*.apj"), *(folder / "Logical").rglob("*"), *(folder / "Physical").rglob("*")]):
            if path.suffix.lower() not in PROJECT_FILES:
                continue
            try:
                self.trees[path] = ElementTree.fromstring(DECLARATION.sub(b"", path.read_bytes()))
            except ElementTree.ParseError as error:
                self.unreadable[path] = f"not valid XML: {error}"
        self.entries = {path.relative_to(folder).as_posix().lower() for path in folder.rglob("*")}  # Windows ignores case

    def exists(self, path):
        return path.relative_to(self.folder).as_posix().lower() in self.entries

    def elements(self, path, *tags):
        """The elements with one of these names, whatever their namespace."""
        return [found for found in self.trees[path].iter() if found.tag.rpartition("}")[2] in tags]

    def problems(self, path):
        if path in self.unreadable:
            return [self.unreadable[path]]
        kind = path.suffix.lower()
        if kind == ".iom":
            return self.mapping_problems(path)
        if kind == ".sw":
            return self.task_problems(path)
        if kind == ".opct":
            sources = {tag.get("SourceProgram") for tag in self.elements(path, "Tag")} - {None, ""}
            return [f"program {name} of an OPC tag does not exist" for name in sorted(sources) if name.lower() not in self.programs()]
        listed = [(item.text or "").strip() for item in self.elements(path, "File", "Object") if item.get("Reference") != "true"]
        return [f"{name} is missing" for name in listed if name and not self.exists(path.parent / name)]

    def programs(self):
        return {path.parent.name.lower() for path in self.trees if path.suffix.lower() == ".prg"}

    def task_problems(self, path):
        tasks = self.elements(path, "Task")
        found = [f"task {name} is listed {count} times" for name, count in collections.Counter(task.get("Name") for task in tasks).items() if count > 1]
        for task in tasks:
            source = (task.get("Source") or "").rpartition(".")[0]  # Pumps.main.prg is the folder Pumps/main
            if source and not self.exists(self.folder / "Logical" / source.replace(".", "/")):
                found.append(f"program {source} of task {task.get('Name')} does not exist")
        return found

    def mapping_problems(self, path):
        hardware = path.parent.parent / "Hardware.hw"
        modules = {module.get("Name") for module in self.elements(hardware, "Module")} if hardware in self.trees else None
        found, outputs = [], collections.Counter()
        for variable, direction, module, channel in MAPPING.findall(COMMENT.sub("", path.read_text("latin-1"))):
            if modules is not None and module not in modules:
                found.append(f"module {module}, used by {variable}, does not exist")
            outputs[f"{module}.{channel.strip()}"] += direction == "Q"
        return found + [f"output {name} is used {count} times" for name, count in outputs.items() if count > 1]


def main(report):
    suite = ElementTree.Element("testsuite")
    for marker in sorted(Path(".").rglob("*.apj")):
        project = Project(marker.parent)
        for path in sorted([*project.trees, *project.unreadable, *(project.folder / "Physical").rglob("*.iom")]):
            name = path.relative_to(project.folder).as_posix()
            case = ElementTree.SubElement(suite, "testcase", classname=marker.stem, name=name)
            if problems := project.problems(path):
                text = "\n".join(problems).encode("ascii", "backslashreplace").decode()
                ElementTree.SubElement(case, "failure").text = text
                print(f"failure: {marker.stem}/{name}: {text}")
    ElementTree.ElementTree(suite).write(report)
    return any(case.find("failure") is not None for case in suite)


if __name__ == "__main__":
    sys.exit(main("/report.xml"))
