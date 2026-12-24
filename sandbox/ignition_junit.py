"""Check every Ignition project below the current folder and write /report.xml. This file runs inside the sandbox.

It finds unreadable files, files that resource.json lists but nobody saved, and references to views, named queries and tags
that do not exist. Scripts are only checked for brackets and indentation, because Ignition uses Python 2.
Tags are checked against tag exports (JSON) in the same repository. What cannot be checked is reported as skipped.
"""
import io
import json
import re
import sys
import tokenize
import xml.etree.ElementTree as ElementTree
from pathlib import Path

VIEWS, QUERIES = "com.inductiveautomation.perspective/views", "ignition/named-query"
TAG = re.compile(r"\[([^\[\]{}/\"']+)\]([^\[\]{}\"'\\]+)")
QUERY_CALL = re.compile(r"runNamedQuery\(\s*[\"']([^\"']+)[\"']")
POPUP_CALL = re.compile(r"openPopup\(\s*[\"'][^\"']*[\"']\s*,\s*[\"']([^\"']+)[\"']")


def values(node, path=()):
    """Every (path, value) in a JSON document, where a path is a tuple of keys."""
    yield path, node
    for key, child in node.items() if isinstance(node, dict) else enumerate(node) if isinstance(node, list) else ():
        yield from values(child, (*path, key))


def names_below(folder, file):
    return {found.parent.relative_to(folder).as_posix() for found in folder.rglob(file)}


def is_fixed(reference):
    return isinstance(reference, str) and reference and "{" not in reference


def exported_tags(root):
    """Tag paths without their provider, or None if the repository holds no tag export."""
    found, any_export = set(), False

    def add(tags, prefix):
        for tag in tags:
            path = prefix + tag.get("name", "")
            found.add(path.lower())
            add(tag.get("tags", []), path + "/" if path else "")

    for path in root.rglob("*.json"):
        try:
            content = json.loads(path.read_text("utf-8"))
        except ValueError:
            continue
        for export in content if isinstance(content, list) else [content]:
            if isinstance(export, dict) and (isinstance(export.get("tags"), list) or "tagType" in export):
                any_export = True
                add([export], "")
    return found if any_export else None


class Project:
    def __init__(self, folder, tags):
        self.folder, self.tags = folder, tags
        self.views, self.queries = names_below(folder / VIEWS, "view.json"), names_below(folder / QUERIES, "query.sql")
        self.parent = json.loads((folder / "project.json").read_text("utf-8")).get("parent")

    def problems(self, path):
        """What is wrong with one file, as (kind, text) with kind "failure" or "skipped"."""
        if path.suffix == ".py":
            return self.script_problems(path.read_text("utf-8"))
        try:
            content = json.loads(path.read_text("utf-8"))
        except ValueError as error:
            return [("failure", f"not valid JSON: {error}")]
        if path.name == "resource.json":
            return [("failure", f"{name} is missing") for name in content.get("files", []) if not (path.parent / name).exists()]
        found = []
        for where, value in values(content):
            if isinstance(value, str):
                found += self.text_problems(where, value)
            elif isinstance(value, dict) and value.get("type") == "ia.display.view":
                found += self.missing("view", self.views, value.get("props", {}).get("path"))
        return found

    def text_problems(self, where, value):
        found = self.missing("view", self.views, value) if where[-1] == "viewPath" else []
        for name in QUERY_CALL.findall(value):
            found += self.missing("named query", self.queries, name)
        for name in POPUP_CALL.findall(value):
            found += self.missing("view", self.views, name)
        if where[-1] in ("script", "code"):
            found += self.script_problems(value)
        elif where[-1] in ("tagPath", "expression"):
            found += self.tag_problems(value)
        return found

    def missing(self, kind, known, name):
        if not is_fixed(name) or name.strip("/") in known:
            return []
        if self.parent:
            return [("skipped", f"{kind} {name} may be in the parent project {self.parent}")]
        return [("failure", f"{kind} {name} does not exist")]

    def tag_problems(self, text):
        found = []
        for provider, path in TAG.findall(text):
            path = path.strip().lower()
            if provider.lower() in ("system", "client", "~", "."):
                continue
            if self.tags is None:
                found.append(("skipped", "no tag export in the repository, so tags were not checked"))
            elif path not in self.tags and path.rpartition(".")[0] not in self.tags:
                found.append(("failure", f"tag [{provider}]{path} does not exist"))
        return found

    @staticmethod
    def script_problems(script):
        script = script.expandtabs(8)  # Python 2 reads a tab as up to 8 columns, so it may be mixed with spaces
        try:
            list(tokenize.generate_tokens(io.StringIO("if 1:\n" + script if script[:1] in " \t" else script).readline))
        except (tokenize.TokenError, IndentationError) as error:
            return [("failure", f"script: {error.args[0]}")]
        except SyntaxError:
            pass  # old spellings such as 0777 are fine in Python 2
        return []


def main(report):
    root, suite = Path("."), ElementTree.Element("testsuite")
    tags = exported_tags(root)
    for marker in sorted(root.rglob("project.json")):
        folder = marker.parent
        if not (folder / "ignition").is_dir() and not (folder / "com.inductiveautomation.perspective").is_dir():
            continue
        project = Project(folder, tags)
        for path in sorted([*folder.rglob("*.json"), *folder.rglob("*.py")]):
            name = path.relative_to(folder).as_posix()
            case = ElementTree.SubElement(suite, "testcase", classname=folder.resolve().name, name=name)
            problems = sorted(set(project.problems(path)))  # failures come first
            if problems:
                kind = problems[0][0]
                lines = [text for found, text in problems if found == kind]
                ElementTree.SubElement(case, kind).text = "\n".join(lines).encode("ascii", "backslashreplace").decode()
                print(f"{kind}: {folder.name}/{name}: {'; '.join(lines)}")
    ElementTree.ElementTree(suite).write(report)
    return any(case.find("failure") is not None for case in suite)


if __name__ == "__main__":
    sys.exit(main("/report.xml"))
