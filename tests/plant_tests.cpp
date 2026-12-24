// Fast tests for Ignition projects and PLC code.
#include "plc.hpp"
#include "testing.hpp"
#include "tree.hpp"

using namespace jobs;

// Whether both edits are in the result, whichever comes first.
static bool unites(const Text& base, const Text& one, const Text& other, const Text& path, const Text& expected) {
    auto united = unite(base, {one, other}, path);
    if (united && *united != expected) std::cerr << *united;
    return united == expected && unite(base, {other, one}, path) == expected;
}

static bool refuses(const Text& base, const Text& one, const Text& other, const Text& path) {
    return !unite(base, {one, other}, path) && !unite(base, {other, one}, path);
}

// Ignition

static const Text VIEW = R"({
  "custom": {},
  "root": {
    "children": [
      {
        "meta": {
          "name": "Speed"
        },
        "position": {
          "x": 10
        },
        "propConfig": {
          "props.text": {
            "binding": {
              "config": {
                "tagPath": "[default]Line 1/Speed"
              },
              "transforms": [
                {
                  "code": "\tif value is None:\n\t\treturn \u0027none\u0027\n\tresult \u003d value\n\treturn result",
                  "type": "script"
                }
              ],
              "type": "tag"
            }
          }
        },
        "type": "ia.display.label"
      }
    ],
    "meta": {
      "name": "root"
    },
    "type": "ia.container.coord"
  }
})";

static Text component(const Text& name) {
    return ",\n      {\n        \"meta\": {\n          \"name\": \"" + name + "\"\n        },\n        \"type\": \"ia.input.button\"\n      }";
}

static void views_are_united_by_component_and_setting() {
    const Text path = "views/Main/view.json", end = "\n    ],\n    \"meta\"";
    auto with = [&](const Text& more) { return replace(VIEW, end, more + end); };
    EXPECT(unites(VIEW, with(component("Start")), with(component("Stop")), path, with(component("Start") + component("Stop"))));
    EXPECT(refuses(VIEW, with(component("Start")), with(replace(component("Start"), "button", "toggle")), path));

    const Text moved = replace(VIEW, "\"x\": 10", "\"x\": 20"), taller = replace(VIEW, "\"x\": 10", "\"x\": 10,\n          \"y\": 5");
    EXPECT(unites(VIEW, moved, taller, path, replace(taller, "\"x\": 10", "\"x\": 20")));
    EXPECT(refuses(VIEW, moved, replace(VIEW, "\"x\": 10", "\"x\": 30"), path));

    const Text first = replace(VIEW, "None:", "None or value \\u003c 0:"), last = replace(VIEW, "return result", "return result * 2");
    EXPECT(unites(VIEW, first, last, path, replace(first, "return result", "return result * 2")));
    EXPECT(refuses(VIEW, replace(VIEW, "return result", "return 1"), last, path));

    const Text params = replace(VIEW, "\"custom\": {}", "\"custom\": {\n    \"a\": 1\n  }"), more = replace(VIEW, "\"custom\": {}", "\"custom\": {\n    \"b\": 2\n  }");
    EXPECT(unites(VIEW, params, more, path, replace(VIEW, "\"custom\": {}", "\"custom\": {\n    \"a\": 1,\n    \"b\": 2\n  }")));
}

static void the_newest_save_of_a_resource_wins() {
    const Text base = R"({
  "scope": "G",
  "restricted": false,
  "attributes": {
    "lastModification": {
      "actor": "ana",
      "timestamp": "2026-10-05T12:16:37Z"
    },
    "lastModificationSignature": "aa"
  }
})";
    const Text one = replace(replace(base, "ana", "ben"), "10-05", "11-01"), other = replace(replace(base, "ana", "abe"), "10-05", "12-01");
    EXPECT(unites(base, replace(one, "false", "true"), other, "views/Main/resource.json", replace(other, "false", "true")));
    EXPECT(refuses(base, replace(one, "\"G\"", "\"A\""), replace(other, "\"G\"", "\"C\""), "views/Main/resource.json"));
}

static void tags_are_united_by_name() {
    const Text base = "{\n  \"tags\": [\n    {\n      \"name\": \"Speed\",\n      \"value\": 0\n    },\n    {\n      \"name\": \"Level\",\n      \"value\": 0\n    }\n  ]\n}";
    const Text edited = replace(base, "\"Level\",\n      \"value\": 0", "\"Level\",\n      \"value\": 1");
    const Text removed = replace(base, "    {\n      \"name\": \"Speed\",\n      \"value\": 0\n    },\n", "");
    EXPECT(unites(base, edited, removed, "tags.json", replace(removed, "\"value\": 0", "\"value\": 1")));
    EXPECT(refuses(base, replace(base, "\"value\": 0", "\"value\": 2"), removed, "tags.json"));
}

static void broken_json_is_never_produced() {
    EXPECT(read_json(VIEW));
    for (const Text& text : Texts{"{\"a\": 1, \"a\": 2}", "{\"a\": 1,}", "{\"a\" 1}", "[1 2]", "{", "\"a", "{\"a\": x}", ""}) EXPECT(!read_json(text));
    for (const Text& text : Texts{"<a><b></a></b>", "<a", "<a b=\"1\" b=\"2\"/>", "<a/><b/>", "text"}) EXPECT(!read_xml(text));
    const Text script = "\tif a < 1 && b == 'x':\n\t\tprint \"\\\\\"";
    EXPECT(unquote(quote(script)) == script);
    Text deep;
    for (int i = 0; i < 100000; ++i) deep += "[";
    EXPECT(!read_json(deep));
}

// PLC code

static const Text ROCKWELL = R"(<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<RSLogix5000Content SchemaRevision="1.0" TargetName="Line1" ExportDate="Tue Feb 17 15:38:50 2026">
<Controller Use="Target" Name="Line1">
<Tags>
<Tag Name="Start" TagType="Base" DataType="BOOL"/>
<Tag Name="Motor" TagType="Base" DataType="BOOL"/>
</Tags>
<Programs>
<Program Name="Main" Class="Standard">
<Routines>
<Routine Name="Run" Type="RLL">
<RLLContent>
<Rung Number="0" Type="N">
<Text>
<![CDATA[XIC(Start)OTE(Motor);]]>
</Text>
</Rung>
<Rung Number="1" Type="N">
<Text>
<![CDATA[XIC(Level.High)OTE(Alarm);]]>
</Text>
</Rung>
</RLLContent>
</Routine>
</Routines>
</Program>
<Program Name="Guard" Class="Safety">
<Routines>
<Routine Name="Stop" Type="RLL">
<RLLContent>
<Rung Number="0" Type="N">
<Text>
<![CDATA[XIC(Door)OTE(Safe);]]>
</Text>
</Rung>
</RLLContent>
</Routine>
</Routines>
</Program>
</Programs>
</Controller>
</RSLogix5000Content>
)";

static Text rung(int number, const Text& logic) {
    return "<Rung Number=\"" + std::to_string(number) + "\" Type=\"N\">\n<Text>\n<![CDATA[" + logic + "]]>\n</Text>\n</Rung>\n";
}

static void rockwell_projects_are_united_by_tag_and_rung() {
    const Text path = "Line1.L5X", end = "</RLLContent>\n</Routine>\n</Routines>\n</Program>\n<Program Name=\"Guard\"";
    const Text tag = "<Tag Name=\"Level\" TagType=\"Base\" DataType=\"DINT\"/>\n", other_tag = "<Tag Name=\"Alarm\" TagType=\"Base\" DataType=\"BOOL\"/>\n";
    auto with_tag = [&](const Text& more) { return replace(ROCKWELL, "</Tags>", more + "</Tags>"); };
    EXPECT(unites(ROCKWELL, with_tag(tag), with_tag(other_tag), path, with_tag(other_tag + tag)));

    // A new first rung renumbers the others, which is no edit of them.
    const Text first = rung(0, "XIC(Auto)OTE(Ready);"), old = "<Rung Number=\"0\" Type=\"N\">\n<Text>\n<![CDATA[XIC(Start)";
    const Text added = replace(replace(replace(ROCKWELL, old, first + old), old, replace(old, "0", "1")), "\"1\" Type=\"N\">\n<Text>\n<![CDATA[XIC(Level", "\"2\" Type=\"N\">\n<Text>\n<![CDATA[XIC(Level");
    const Text edited = replace(ROCKWELL, "OTE(Alarm)", "OTE(Horn)");
    EXPECT(unites(ROCKWELL, added, edited, path, replace(added, "OTE(Alarm)", "OTE(Horn)")));
    EXPECT(refuses(ROCKWELL, replace(ROCKWELL, end, rung(2, "XIC(A)OTE(B);") + end), replace(ROCKWELL, end, rung(2, "XIC(C)OTE(D);") + end), path));
    EXPECT(refuses(ROCKWELL, replace(ROCKWELL, "XIC(Start)", "XIO(Start)"), replace(ROCKWELL, "XIC(Start)", "XIC(Begin)"), path));
    EXPECT(refuses(ROCKWELL, replace(ROCKWELL, "XIC(Start)", "XIC(Start)XIO(Level)"), edited, path));  // both edit logic of Level

    const Text exported = replace(added, "Tue Feb 17", "Wed Feb 18"), later = replace(edited, "Tue Feb 17", "Wed Mar 18");
    EXPECT(unites(ROCKWELL, exported, later, path, replace(replace(added, "OTE(Alarm)", "OTE(Horn)"), "Tue Feb 17", "Wed Mar 18")));
}

static void safety_changes_are_noticed() {
    EXPECT(changes_safety(ROCKWELL, replace(ROCKWELL, "XIC(Door)", "XIO(Door)"), "Line1.L5X"));
    EXPECT(changes_safety(ROCKWELL, replace(ROCKWELL, "Class=\"Safety\"", "Class=\"Standard\""), "Line1.L5X"));
    EXPECT(changes_safety("", ROCKWELL, "Line1.L5X"));
    EXPECT(changes_safety(ROCKWELL, "<RSLogix5000Content broken", "Line1.L5X"));
    EXPECT(changes_safety(ROCKWELL, "a damaged file", "Line1.L5X") && changes_safety(ROCKWELL, "a damaged file", "Line1.txt"));
    EXPECT(changes_safety("<RSLogix5000Content>\n</RSLogix5000Content>\n", "<RSLogix5000Content broken", "Line1.L5X"));
    EXPECT(!changes_safety(ROCKWELL, replace(ROCKWELL, "XIC(Start)", "XIO(Start)"), "Line1.L5X"));
    const Text block = "<Document>\n<Engineering version=\"V18\"/>\n<ProgrammingLanguage>F_LAD</ProgrammingLanguage>\n</Document>\n";
    EXPECT(changes_safety(block, block + " ", "Stop.xml"));
    EXPECT(!changes_safety("a", "b", "notes.txt"));
}

static void twincat_methods_and_variables_are_united() {
    const Text base = "<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n<TcPlcObject Version=\"1.1.0.1\">\r\n  <POU Name=\"FB_Motor\" Id=\"{1}\">\r\n    <Declaration><![CDATA[FUNCTION_BLOCK FB_Motor\r\nVAR_INPUT\r\n\tbStart : BOOL;\r\nEND_VAR\r\n]]></Declaration>\r\n"
                      "    <Implementation>\r\n      <ST><![CDATA[bRun := bStart;\r\n\r\nnCount := nCount + 1;]]></ST>\r\n    </Implementation>\r\n  </POU>\r\n</TcPlcObject>";
    auto declares = [&](const Text& line) { return replace(base, "\tbStart : BOOL;\r\n", "\tbStart : BOOL;\r\n" + line); };
    auto method = [&](const Text& name) { return replace(base, "  </POU>", "    <Method Name=\"" + name + "\" Id=\"{" + name + "}\">\r\n    </Method>\r\n  </POU>"); };
    EXPECT(unites(base, declares("\tbStop : BOOL;\r\n"), declares("\tnSpeed : INT;\r\n"), "FB_Motor.TcPOU", declares("\tbStop : BOOL;\r\n\tnSpeed : INT;\r\n")));
    auto both = unite(base, {method("Open"), method("Close")}, "FB_Motor.TcPOU");
    EXPECT(both && read_xml(*both) && both->contains("\"Open\"") && both->contains("\"Close\""));
    const Text slower = replace(base, "nCount + 1", "nCount + 2");
    EXPECT(unites(base, replace(base, ":= bStart", ":= NOT bStart"), slower, "FB_Motor.TcPOU", replace(slower, ":= bStart", ":= NOT bStart")));
    EXPECT(refuses(base, replace(base, ":= bStart", ":= bStart AND nCount > 0"), slower, "FB_Motor.TcPOU"));
}

static void structured_text_is_united_by_block() {
    const Text base = "FUNCTION_BLOCK \"Motor\"\nVERSION : 0.1\n   VAR_INPUT\n      Start : Bool;   // button\n   END_VAR\n\nBEGIN\n\t#Run := #Start;\n\n\t#Count := #Count + 1;\nEND_FUNCTION_BLOCK\n\n"
                      "FUNCTION_BLOCK \"Valve\"\nBEGIN\n\t#Open := #Start;\nEND_FUNCTION_BLOCK\n";
    for (const Text& path : Texts{"plc.scl", "plc.st"}) {
        auto blocks = divide(base, path);
        EXPECT(blocks && std::ranges::count_if(*blocks, [](const Block& block) { return !block.defines.empty(); }) == 3);
        auto declares = [&](const Text& line) { return replace(base, "button\n", "button\n" + line); };
        EXPECT(unites(base, declares("      A : Int;\n"), declares("      B : Int;\n"), path, declares("      A : Int;\n      B : Int;\n")));
        auto with = [&](const Text& name) { return base + "\nFUNCTION \"" + name + "\" : Void\nBEGIN\n\t;\nEND_FUNCTION\n"; };
        auto both = unite(base, {with("One"), with("Two")}, path);
        EXPECT(both && occurrences(*both, "END_FUNCTION\n") == 2);
        const Text run = replace(base, "#Run := #Start", "#Run := NOT #Start");
        EXPECT(unites(base, run, replace(base, "+ 1", "+ 2"), path, replace(run, "+ 1", "+ 2")));
        EXPECT(unites(base, run, replace(base, "#Open := #Start", "#Open := NOT #Start"), path, replace(run, "#Open := #Start", "#Open := NOT #Start")));
        EXPECT(refuses(base, run, replace(base, "+ 1;", "+ 1;\n\t#Start := FALSE;"), path));
        EXPECT(refuses(base, replace(base, "Start : Bool", "Begin : Bool"), replace(base, "button", "green button"), path));  // never word by word
    }
}

static void automation_studio_projects_are_united() {
    const Text package = "\xEF\xBB\xBF<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n<?AutomationStudio Version=4.12.6.106 FileVersion=\"4.9\"?>\r\n"
                         "<Package xmlns=\"http://br-automation.co.at/AS/Package\">\r\n  <Objects>\r\n    <Object Type=\"File\">Global.var</Object>\r\n  </Objects>\r\n</Package>\r\n";
    auto lists = [&](const Text& file) { return replace(package, "</Object>\r\n", "</Object>\r\n    <Object Type=\"Program\">" + file + "</Object>\r\n"); };
    auto both = unite(package, {lists("pump"), lists("fan")}, "Logical/Package.pkg");
    EXPECT(both && both->contains(">pump<") && both->contains(">fan<") && occurrences(*both, "Global.var") == 1);

    // Tasks run in their order, so two new ones at one place are for a person.
    const Text software = "<?AutomationStudio Version=4.12?>\n<SwConfiguration>\n  <TaskClass Name=\"Cyclic#1\">\n    <Task Name=\"io\" Version=\"1.0\" />\n  </TaskClass>\n  <TaskClass Name=\"Cyclic#2\">\n    <Task Name=\"log\" Version=\"1.0\" />\n  </TaskClass>\n</SwConfiguration>\n";
    auto runs = [&](const Text& after, const Text& task) { return replace(software, after, after + "\n    <Task Name=\"" + task + "\" />"); };
    const Text io = "<Task Name=\"io\" Version=\"1.0\" />", log = "<Task Name=\"log\" Version=\"1.0\" />";
    EXPECT(refuses(software, runs(io, "pump"), runs(io, "fan"), "Cpu.sw"));
    EXPECT(unites(software, runs(io, "pump"), runs(log, "fan"), "Cpu.sw", replace(runs(io, "pump"), log, log + "\n    <Task Name=\"fan\" />")));

    const Text hardware = "<?AutomationStudio Version=4.12?>\n<Hardware>\n  <Module Name=\"PLC1\" Type=\"X20CP1585\">\n    <Parameter ID=\"Port\" Value=\"1\" />\n    <Parameter ID=\"Mode\" Value=\"2\" />\n  </Module>\n  <Module Name=\"S1\" Type=\"X20SI4100\">\n    <Parameter ID=\"Pulse\" Value=\"1\" />\n  </Module>\n  <Module Name=\"M1\" Type=\"X20SM1436\">\n    <Parameter ID=\"Amps\" Value=\"1\" />\n  </Module>\n</Hardware>\n";
    const Text port = replace(hardware, "\"Port\" Value=\"1\"", "\"Port\" Value=\"5\""), mode = replace(hardware, "\"Mode\" Value=\"2\"", "\"Mode\" Value=\"6\"");
    EXPECT(unites(hardware, port, mode, "Hardware.hw", replace(port, "\"Mode\" Value=\"2\"", "\"Mode\" Value=\"6\"")));
    EXPECT(!changes_safety(hardware, port, "Hardware.hw") && !changes_safety(hardware, replace(hardware, "\"Amps\" Value=\"1\"", "\"Amps\" Value=\"2\""), "Hardware.hw"));
    EXPECT(changes_safety(hardware, replace(hardware, "\"Pulse\" Value=\"1\"", "\"Pulse\" Value=\"2\""), "Hardware.hw"));
    EXPECT(changes_safety("a", "b", "Physical/Config1/mappSafety/Safety.bin"));

    const Text types = "TYPE\n\tPump : STRUCT\n\t\tspeed : REAL;\n\tEND_STRUCT;\nEND_TYPE\n";
    auto declares = [&](const Text& name) { return replace(types, "END_TYPE", "\t" + name + " : STRUCT\n\t\tid : INT;\n\tEND_STRUCT;\nEND_TYPE"); };
    auto more = unite(types, {declares("Fan"), declares("Valve")}, "Global.typ");
    EXPECT(more && more->contains("Fan : STRUCT\n\t\tid : INT;\n\tEND_STRUCT;") && more->contains("Valve : STRUCT") && occurrences(*more, "END_STRUCT") == 3);
    auto member = [&](const Text& name) { return replace(types, "REAL;\n", "REAL;\n\t\t" + name + " : INT;\n"); };
    EXPECT(refuses(types, member("a"), member("b"), "Global.typ"));  // their order is their place in memory

    const Text mapping = "VAR_CONFIG\n\t::start AT %IX.\"X20DI9371\".DigitalInput01;\nEND_VAR\n";
    auto maps = [&](const Text& name) { return replace(mapping, "END_VAR", "\t::pump:" + name + " AT %IX.\"X20DI9371\"." + name + ";\nEND_VAR"); };
    auto mapped = unite(mapping, {maps("DigitalInput02"), maps("DigitalInput03")}, "IoMap.iom");
    EXPECT(mapped && mapped->contains("::pump:DigitalInput02 ") && mapped->contains("::pump:DigitalInput03 "));
    const Text globals = "VAR\n\tspeed : REAL; (*m/min*)\nEND_VAR\nVAR RETAIN\n\thours : UDINT;\nEND_VAR\n";
    EXPECT(std::ranges::any_of(*divide(globals, "Global.var"), [](const Block& block) { return block.defines == "speed"; }));
    auto variable = [&](const Text& name) { return replace(globals, "END_VAR", "\t" + name + " : INT;\nEND_VAR"); };
    auto all = unite(globals, {variable("a1"), variable("b1")}, "Global.var");
    EXPECT(all && all->contains("\ta1 : INT;\n") && all->contains("\tb1 : INT;\n"));
}

static void automation_basic_is_code_too() {
    const Text base = "PROGRAM _CYCLIC\n\n\tif (mode = 1) then\t; it's automatic\n\t\tspeed = REAL(input) * 2\n\telse\n\t\tspeed = 0\n\tendif\n\n\tvar_count = 1\n\n\tstrcpy(adr(note_1), adr(text[1]))\n\n"
                      "\tlevel = 5\n\n\tstrcpy(adr(note_2), adr(label[2]))\n\n\tcase step of\n\t\taction 1:\n\t\t\tvalve = 1\n\t\tendaction\n\tendcase\n\n\tTON_1.IN = start\n\n\tTON_1()\n\nEND_PROGRAM\n";
    EXPECT(divide(base, "pump.ab"));
    auto edit = [&](const Text& from, const Text& to) { return replace(base, from, to); };
    const Text speed = edit("* 2", "* 3"), level = edit("level = 5", "level = 6");
    EXPECT(unites(base, speed, level, "pump.ab", replace(speed, "level = 5", "level = 6")));
    EXPECT(refuses(base, speed, edit("level = 5", "level = speed"), "pump.ab"));
    EXPECT(refuses(base, speed, edit("valve = 1", "valve = speed"), "pump.ab"));  // an action is a step, not a unit of its own
    EXPECT(unites(base, speed, edit("level = 5", "level = 6 ; speed"), "pump.ab", replace(speed, "level = 5", "level = 6 ; speed")));
    const Text first = edit("text[1]", "name[1]");  // calling one function does not connect two lines, but one timer does
    EXPECT(unites(base, first, edit("label[2]", "line[2]"), "pump.ab", replace(first, "label[2]", "line[2]")));
    EXPECT(refuses(base, edit("IN = start", "IN = stop"), edit("TON_1()", "TON_1() ; now"), "pump.ab"));
}

static void values_are_never_united_inside_a_line() {
    const Text line = "\"%P\",$00,$0e,'W','B',$00,$08,\"speed\"\n";
    EXPECT(refuses(line, replace(line, "$00", "$01"), replace(line, "speed", "level"), "can.dat"));
}

static void unknown_plc_files_are_never_united() {
    Text block = "<Document>\n  <Engineering version=\"V18\" />\n";
    for (int i = 0; i < 9; ++i) block += "  <Part ID=\"" + std::to_string(i) + "\" />\n";
    block += "</Document>\n";
    EXPECT(refuses(block, replace(block, "ID=\"1\"", "ID=\"A\""), replace(block, "ID=\"7\"", "ID=\"B\""), "Motor.xml"));
    EXPECT(unite(block, {block, block + "\n"}, "Motor.xml") == block + "\n");
}

static void operands_are_compared_as_whole_things() {
    EXPECT(operands("XIC(Start)TON(Delay,?,?)MOV(5,Line.Speed);") == std::set<Text>({"START", "DELAY", "LINE.SPEED"}));
    EXPECT(operands("IF #Run AND \"Motor\".On THEN (* Stop *) x := 1; END_IF // Horn") == std::set<Text>({"RUN", "MOTOR.ON", "X"}));
    EXPECT(share_operands({"MOTOR"}, {"MOTOR.ON"}) && !share_operands({"MOTOR1"}, {"MOTOR"}) && !share_operands({"A.X"}, {"A.Y"}));
}

int main() {
    return run_tests({
        {"views are united by component and setting", views_are_united_by_component_and_setting},
        {"the newest save of a resource wins", the_newest_save_of_a_resource_wins},
        {"tags are united by name", tags_are_united_by_name},
        {"broken JSON is never produced", broken_json_is_never_produced},
        {"Rockwell projects are united by tag and rung", rockwell_projects_are_united_by_tag_and_rung},
        {"safety changes are noticed", safety_changes_are_noticed},
        {"TwinCAT methods and variables are united", twincat_methods_and_variables_are_united},
        {"structured text is united by block", structured_text_is_united_by_block},
        {"automation studio projects are united", automation_studio_projects_are_united},
        {"automation basic is code too", automation_basic_is_code_too},
        {"values are never united inside a line", values_are_never_united_inside_a_line},
        {"unknown PLC files are never united", unknown_plc_files_are_never_united},
        {"operands are compared as whole things", operands_are_compared_as_whole_things},
    });
}
