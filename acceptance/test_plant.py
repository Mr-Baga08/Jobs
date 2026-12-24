"""Ignition projects and PLC code through the whole program."""
import json, unittest
from pathlib import Path
from support import OK_TEST, Jobs, Repo, project

VIEWS, QUERIES = "line/com.inductiveautomation.perspective/views", "line/ignition/named-query"
IGNITION = [{"name": "ignition", "command": ["python3", "/jobs/ignition_junit.py"]}]


def ignition_json(content):
    """The way Ignition writes it: two spaces, sorted, no line feed at the end."""
    return json.dumps(content, indent=2, sort_keys=True)
def label(name, **more):
    return {"meta": {"name": name}, "type": "ia.display.label", **more}
def view(*children):
    return ignition_json({"root": {"children": list(children), "meta": {"name": "root"}, "type": "ia.container.flex"}})
def resource(actor, day, file="view.json"):
    return ignition_json({"files": [file], "scope": "G", "version": 1, "attributes": {
        "lastModification": {"actor": actor, "timestamp": f"2026-12-{day}T08:00:00Z"}, "lastModificationSignature": actor * 8}})
def bound(tag):
    return {"propConfig": {"props.text": {"binding": {"type": "tag", "config": {"tagPath": tag}}}}}
def tags(*names):
    return ignition_json({"name": "Line", "tagType": "Folder", "tags": [{"name": name, "tagType": "AtomicTag"} for name in names]})
AUTOMATION_STUDIO = [{"name": "br", "command": ["python3", "/jobs/automation_studio_junit.py"]}]
def br_xml(kind, content):
    return f'<?xml version="1.0" encoding="utf-8"?>\n<?AutomationStudio Version=4.12.6.106 FileVersion="4.9"?>\n<{kind} xmlns="http://br-automation.co.at/AS/{kind}">\n{content}</{kind}>\n'
def package(*names):
    return br_xml("Package", "  <Objects>\n" + "".join(f'    <Object Type="Program">{name}</Object>\n' for name in names) + "  </Objects>\n")
def tasks(*names):
    return br_xml("SwConfiguration", "".join(f'  <TaskClass Name="Cyclic#{number}">\n    <Task Name="{name}" Source="{name}.prg" />\n  </TaskClass>\n'
                                             for number, name in enumerate(names, 1)))
def mapping(*pairs):
    return "VAR_CONFIG\n" + "".join(f'\t::{name} AT %QX."DO1".{channel};\n' for name, channel in pairs) + "END_VAR\n"
def rung(number, logic):
    return f'<Rung Number="{number}" Type="N">\n<Text>\n<![CDATA[{logic}]]>\n</Text>\n</Rung>\n'
def l5x(*rungs, safety="XIC(Door)OTE(Safe);", day=17):
    routine = '<Routine Name="Run" Type="RLL">\n<RLLContent>\n{}</RLLContent>\n</Routine>\n'
    return (f'<?xml version="1.0"?>\n<RSLogix5000Content ExportDate="Tue Feb {day} 15:38:50 2026">\n<Programs>\n<Program Name="Main">\n'
            + routine.format("".join(rung(*pair) for pair in enumerate(rungs))) + '</Program>\n<Program Name="Guard" Class="Safety">\n'
            + routine.format(rung(0, safety)) + "</Program>\n</Programs>\n</RSLogix5000Content>\n")


class Plant(unittest.TestCase):
    def setUp(self):
        self.repo, self.j = Repo(), Jobs()
        self.addCleanup(self.repo.close)
        self.addCleanup(self.j.close)
    def cmd(self, *args, code=0):
        got, out, err = self.j.cli(*args)
        self.assertEqual(got, code, f"{args}: {out}{err}")
        return out + err
    def submit(self, name, files):
        if not (folder := Path(self.j.home, "workspaces/proj", name)).exists():
            self.cmd("start", "proj", name)
        for path, text in files.items():
            (folder / path).parent.mkdir(parents=True, exist_ok=True)
            (folder / path).write_text(text)
        return json.loads(self.cmd("submit", "proj", name, "--json"))["warnings"]
    def combine(self):
        data = json.loads(self.j.cli("combine", "proj", "--json")[1])
        return data["run_id"], {change["name"]: (change["outcome"], change["reason"]) for change in data["changes"]}
    def file(self, run, path):
        return self.repo.git("show", f"{self.run_branch(run)}:{path}")
    def run_branch(self, run):
        if not self.repo.git("branch", "--list", f"run-{run}"):
            self.cmd("export", str(run), f"run-{run}")
        return f"run-{run}"

    def ignition(self, **files):
        self.repo.commit({"line/project.json": ignition_json({"title": "Line", "parent": ""}), "tags.json": tags("Speed", "Level"),
                          f"{VIEWS}/Main/view.json": view(label("Speed", **bound("[default]Line/Speed"))),
                          f"{VIEWS}/Main/resource.json": resource("ana", 10), f"{VIEWS}/Help/view.json": view(),
                          f"{QUERIES}/Orders/query.sql": "SELECT 1\n", **files})
        project(self.j, self.repo, checks=IGNITION)

    def test_two_people_edit_one_view(self):
        self.ignition()
        speed = label("Speed", **bound("[default]Line/Speed"))
        self.submit("ben", {f"{VIEWS}/Main/view.json": view(speed, label("Title")), f"{VIEWS}/Main/resource.json": resource("ben", 12)})
        self.submit("eva", {f"{VIEWS}/Main/view.json": view(speed, label("Level", **bound("[default]Line/Level"))),
                            f"{VIEWS}/Main/resource.json": resource("eva", 11)})
        run, outcomes = self.combine()
        self.assertEqual({outcome for outcome, _ in outcomes.values()}, {"included"})
        children = json.loads(self.file(run, f"{VIEWS}/Main/view.json"))["root"]["children"]
        self.assertEqual({child["meta"]["name"] for child in children}, {"Speed", "Title", "Level"})
        self.assertIn('"ben"', self.file(run, f"{VIEWS}/Main/resource.json"))
    def test_a_removed_tag_that_another_view_uses(self):
        self.ignition()
        self.submit("remove", {"tags.json": tags("Speed")})
        warnings = self.submit("use", {f"{VIEWS}/New/view.json": view(label("Level", **bound("[default]Line/Level")))})
        self.assertTrue(any("uses Level, which remove removes" in warning for warning in warnings), warnings)
        _, outcomes = self.combine()
        self.assertEqual([outcomes["remove"][0], outcomes["use"][0]], ["included", "failed"])
    def test_broken_references_do_not_pass(self):
        self.ignition()
        script = {"events": {"dom": {"onClick": {"config": {"script": "\tsystem.db.runNamedQuery(\"Orders\")"}}}}}
        broken = {"tag": view(label("A", **bound("[default]Line/Gone"))), "view": view(label("A", props={"viewPath": "Nowhere"})),
                  "query": view(json.loads(json.dumps(label("A", **script)).replace("Orders", "Gone"))), "json": "{", "script": view(label("A", script="\tprint (1"))}
        python2 = {"script": "\tif 1:\n\t    print 1\n    # a comment\n\tx = 1"}  # a tab and four spaces, as Ignition 8 saves them
        self.submit("good", {f"{VIEWS}/good/view.json": view(label("A", **script), label("B", props={"viewPath": "Help"}), label("C", **python2))})
        for name, text in broken.items():
            self.submit(name, {f"{VIEWS}/{name}/view.json": text})
        _, outcomes = self.combine()
        self.assertEqual({name: outcome for name, (outcome, _) in outcomes.items()}, {"good": "included"} | dict.fromkeys(broken, "failed"))
    def test_without_a_tag_export_nothing_is_called_verified(self):
        self.ignition(**{"tags.json": "{}"})
        run = self.j.check("proj", self.repo.sha("main"))[1]
        self.assertEqual([check["outcome"] for check in run["checks"]], ["inconclusive"])

    def test_automation_studio_project(self):
        program = {"IEC.prg": br_xml("Program", "  <Files>\n    <File>Cyclic.ab</File>\n  </Files>\n"), "Cyclic.ab": "PROGRAM _CYCLIC\n\tlamp = start\t; it's on\nEND_PROGRAM\n"}
        def files(name): return {f"Logical/{name}/{file}": text for file, text in program.items()}
        config = "Physical/Config1/CPU1"
        self.repo.commit({"Line.apj": br_xml("Project", ""), "Logical/Package.pkg": package("mixer"), **files("mixer"), f"{config}/Cpu.sw": tasks("mixer"),
                          f"{config}/IoMap.iom": mapping(("mixer:lamp", "Out1")), "Physical/Config1/Hardware.hw": br_xml("Hardware", '  <Module Name="DO1" Type="X20DO6322" />\n')})
        project(self.j, self.repo, checks=AUTOMATION_STUDIO)
        self.submit("pump", {"Logical/Package.pkg": package("mixer", "pump"), **files("pump"), f"{config}/IoMap.iom": mapping(("mixer:lamp", "Out1"), ("pump:lamp", "Out2"))})
        self.submit("fan", {"Logical/Package.pkg": package("mixer", "fan"), **files("fan")})
        self.submit("same_output", {f"{config}/IoMap.iom": mapping(("fan:lamp", "Out2"), ("mixer:lamp", "Out1"))})
        self.submit("no_file", {f"{config}/Cpu.sw": tasks("mixer", "gone")})
        run, outcomes = self.combine()
        self.assertEqual({name: outcome for name, (outcome, _) in outcomes.items()}, {"pump": "included", "fan": "included", "same_output": "failed", "no_file": "failed"})
        self.assertTrue(all(f">{name}<" in self.file(run, "Logical/Package.pkg") for name in ("mixer", "pump", "fan")))

    def plc(self):
        self.base = ("XIC(Start)OTE(Motor);", "XIC(Level)OTE(Alarm);")
        self.repo.commit({"test_base.py": OK_TEST, "Line.L5X": l5x(*self.base)})
        project(self.j, self.repo)
    def test_rungs_of_one_routine(self):
        self.plc()
        start, level = self.base
        self.submit("first", {"Line.L5X": l5x("XIC(Auto)OTE(Ready);", start, level, day=18)})
        self.submit("last", {"Line.L5X": l5x(start, "XIC(Level)OTE(Horn);", day=19)})
        self.submit("clash", {"Line.L5X": l5x(start + "XIC(Level)", level, day=20)})
        run, outcomes = self.combine()
        self.assertEqual([outcomes[name][0] for name in ("first", "last", "clash")], ["included", "included", "conflict"])
        self.assertEqual(self.file(run, "Line.L5X") + "\n", l5x("XIC(Auto)OTE(Ready);", start, "XIC(Level)OTE(Horn);", day=19))
        # Git would combine these two without a word, so the file must say that someone has to read it.
        self.cmd("update", "proj", "clash", "--with", "last", code=1)
        self.assertIn("belong together", Path(self.j.home, "workspaces/proj/clash/Line.L5X").read_text().splitlines()[1])
        self.cmd("submit", "proj", "clash", code=2)
    def test_a_safety_change_waits_for_a_person(self):
        self.plc()
        warnings = self.submit("guard", {"Line.L5X": l5x(*self.base, safety="OTE(Safe);")})
        self.assertTrue(any("safety" in warning for warning in warnings))
        self.submit("notes", {"notes.txt": "1\n"})
        run, outcomes = self.combine()
        self.assertEqual([outcomes["guard"][0], outcomes["notes"][0]], ["held", "included"])
        self.assertNotIn("<![CDATA[OTE(Safe);]]>", self.file(run, "Line.L5X"))

    def test_a_project_file_only_the_vendor_can_read_waits_for_a_person(self):
        self.repo.commit({"Press/Press.ap21": "<Data />\n", "Press/System/PEData.plf": "blocks 1\n", "Line.ACD": "logic 1\n"})
        project(self.j, self.repo, checks=[{"name": "unit", "command": ["python3", "/jobs/unittest_junit.py", "test_*.py"]}])
        self.repo.commit({"test_ok.py": OK_TEST})
        self.submit("tia", {"Press/System/PEData.plf": "blocks 2\n"})
        self.submit("rockwell", {"Line.ACD": "logic 2\n"})
        self.submit("notes", {"notes.txt": "1\n"})
        _, outcomes = self.combine()
        self.assertEqual([outcomes[name][0] for name in ("tia", "rockwell", "notes")], ["held", "held", "included"])


if __name__ == "__main__":
    unittest.main()
