#include "plc.hpp"

#include <algorithm>
#include <map>

#include "scan.hpp"
#include "tree.hpp"

namespace jobs {

static constexpr size_t BEGINNING = 4000;  // a file says what it is at its start

static Text capitals(View text) {
    Text result(text);
    std::ranges::transform(result, result.begin(), [](unsigned char c) { return std::toupper(c); });
    return result;
}

PlcFile plc_file(View text, const Text& path) {
    const Text extension = capitals(fs::path(path).extension().string());
    const View start = text.substr(0, BEGINNING);
    auto says = [&](View mark) { return start.contains(mark); };
    if (says("<RSLogix5000Content")) return PlcFile::ROCKWELL;
    if (says("<TcPlcObject")) return PlcFile::TWINCAT;
    static const std::set<Text> MAPPINGS = {".OPCT", ".OPCM", ".OPCA", ".OPCP"}, DRAWN = {".LD", ".FBD", ".SFC", ".CFC"};
    if (says("<?AutomationStudio") || says("br-automation.co.at") || MAPPINGS.contains(extension)) return PlcFile::AUTOMATION_STUDIO;
    if (DRAWN.contains(extension) && says("PROGRAM _")) return PlcFile::OTHER;
    if (extension == ".L5X" || extension == ".L5K" || says("www.plcopen.org/xml") || (says("<Document>") && says("<Engineering ")))
        return PlcFile::OTHER;
    static const std::set<Text> SOURCES = {".ST", ".SCL", ".AWL", ".UDT", ".IECST", ".AB", ".VAR", ".TYP", ".FUN", ".IOM", ".VVM", ".PER"};
    if (extension == ".DAT") return PlcFile::VALUES;
    return SOURCES.contains(extension) ? PlcFile::STRUCTURED_TEXT : PlcFile::NONE;
}

// Operands

static Text without_comments(View logic, bool is_basic) {
    Text code;
    while (!logic.empty()) {
        View end = logic.starts_with("(*") ? "*)" : logic.starts_with(is_basic ? ";" : "//") ? "\n" : "";
        if (end.empty()) code += logic.front(), logic.remove_prefix(1);
        else logic.remove_prefix(std::min(logic.find(end, end == "\n" ? 1 : 2), logic.size() - end.size()) + end.size()), code += '\n';
    }
    std::erase(code, '"');  // Siemens writes "Motor".Run
    return code;
}

// What `code` names. Of the names in front of a bracket only those that `is_called` accepts count.
static std::set<Text> names_in(const Text& code, auto is_called) {
    static const std::set<Text> KEYWORDS = {"IF", "THEN", "ELSIF", "ELSE", "CASE", "OF", "FOR", "TO", "BY", "DO", "WHILE", "REPEAT", "UNTIL",
                                            "EXIT", "CONTINUE", "RETURN", "AND", "OR", "XOR", "NOT", "MOD", "TRUE", "FALSE", "REGION",
                                            "ENDIF", "LOOP", "ENDLOOP", "EXITIF", "DOWNTO", "SELECT", "ENDSELECT", "ENDCASE", "STATE", "WHEN",
                                            "NEXT", "ACTION", "ELSEACTION", "ENDACTION", "GOTO"};
    std::set<Text> found;
    for (size_t start = 0; start < code.size();) {
        size_t end = start;
        auto goes_on = [&] { return is_word(code[end]) || (end > start && (code[end] == '.' || (code[end] == ':' && !View(code).substr(end).starts_with(":=")))); };
        while (end < code.size() && goes_on()) ++end;
        Text word = code.substr(start, end - start);
        const bool is_instruction = end < code.size() && code[end] == '(' && !is_called(word);
        if (!word.empty() && !std::isdigit(static_cast<unsigned char>(word[0])) && !is_instruction && !KEYWORDS.contains(word) &&
            !word.starts_with("END_"))
            found.insert(word);
        start = std::max(end, start + 1);
    }
    return found;
}

std::set<Text> operands(View logic) {
    const Text code = capitals(without_comments(logic, false));
    const bool is_ladder = trim(code).ends_with(';') && !code.contains(":=");  // XIC(Start)OTE(Motor);
    return names_in(code, [&](const Text&) { return !is_ladder; });
}

// Motor and Motor.Run are parts of one thing.
bool share_operands(const std::set<Text>& one, const std::set<Text>& other) {
    auto is_part = [](const Text& part, const Text& whole) { return part == whole || part.starts_with(whole + "."); };
    return std::ranges::any_of(one, [&](const Text& a) {
        return std::ranges::any_of(other, [&](const Text& b) { return is_part(a, b) || is_part(b, a); });
    });
}

// Structured text

static bool is_unit(const Text& word) {
    static const std::set<Text> UNITS = {"FUNCTION_BLOCK", "FUNCTION", "PROGRAM", "ORGANIZATION_BLOCK", "DATA_BLOCK", "TYPE",
                                         "METHOD", "PROPERTY", "ACTION", "INTERFACE"};
    return UNITS.contains(word);
}

static Text first_word(View code) {
    size_t size = 0;
    while (size < code.size() && is_word(code[size])) ++size;
    return capitals(code.substr(0, size));
}

// What a unit is called: the last word before any colon, such as Motor in FUNCTION_BLOCK PUBLIC "Motor" : INT
static Text unit_name(View heading) {
    heading = heading.substr(0, heading.find(':'));
    if (size_t extends = std::min(capitals(heading).find(" EXTENDS "), capitals(heading).find(" IMPLEMENTS ")); extends != Text::npos)
        heading = heading.substr(0, extends);
    Text name = trim(heading);
    return trim(name.substr(name.ends_with('"') ? name.rfind('"', name.size() - 2) + 1 : name.find_last_of(" \t") + 1)).substr(0, name.rfind('"'));
}

// Whether a unit begins here. In Automation Basic, "action 1:" is only a step of a case.
static bool begins_unit(View code) {
    const Text word = first_word(code);
    return is_unit(word) && !std::isdigit(static_cast<unsigned char>(unit_name(code).append(" ")[0]));
}

// VAR, VAR_INPUT and so on, but not a variable whose name begins like that.
static bool begins_variables(View code) {
    const Text word = first_word(code);
    return (word == "VAR" || word.starts_with("VAR_")) && !code.contains('=');
}

// In TYPE ... END_TYPE
static bool begins_structure(View code) {
    const Text text = capitals(code);
    return !is_unit(first_word(code)) && text.ends_with("STRUCT") && text.contains(':');
}

// Start in "Start : BOOL;", and ::pump:Start in a mapping such as "::pump:Start AT %IX.Input01;"
static View declared_name(View code) {
    const size_t address = code.starts_with("::") ? code.find(" AT ") : View::npos;
    return code.substr(0, address != View::npos ? address : code.find_first_of(":;{"));
}

static Text without_quotes(Text name) {
    std::erase(name, '"');
    return name;
}

std::vector<Part> divide_structured_text(const std::vector<ScannedLine>& lines) {
    std::vector<Part> parts;
    Texts open;       // the units around this line
    Text variables;   // the kind of VAR section around this line, if any
    auto container = [&] { return !variables.empty() ? (open.empty() ? "" : open.back() + "/") + variables : open.empty() ? "" : open.back(); };
    auto name = [&](View own) { return (open.empty() ? "" : open.back() + "/") + (variables.empty() ? "" : variables + "/") + Text(own); };
    auto finish_body = [&](size_t line) {
        const size_t start = parts.empty() ? 0 : parts.back().last_line;
        const bool has_code = std::any_of(lines.begin() + start, lines.begin() + line, [](const ScannedLine& it) { return !it.code.empty(); });
        if (has_code) parts.push_back({name("body"), false, line, "", container()});
    };
    for (size_t i = 0; i < lines.size(); ++i) {
        const Text& code = lines[i].code;
        const Text word = first_word(code);
        if (!variables.empty()) {
            if (word == "END_VAR") parts.push_back({name("end"), false, i + 1, "", container()}), variables.clear();
            else if (code.ends_with(';') && lines[i].depth == 0) {
                const Text variable = without_quotes(trim(declared_name(code)));
                const bool visible = open.empty() || (variables != "VAR" && variables != "VAR_TEMP");
                parts.push_back({name(variable), true, i + 1, visible ? variable : "", container()});
            }
        } else if (begins_variables(code)) {
            finish_body(i);
            parts.push_back({name(word), false, i + 1, "", container()});
            variables = word;
        } else if (begins_unit(code) || (!open.empty() && begins_structure(code))) {
            finish_body(i);
            const bool is_structure = !is_unit(word);
            const Text unit = without_quotes(is_structure ? trim(declared_name(code)) : unit_name(code));
            parts.push_back({name((is_structure ? "STRUCT" : word) + " " + unit), true, i + 1, unit, container()});
            open.push_back(parts.back().name);
        } else if (!open.empty() && word.starts_with("END_") && (is_unit(word.substr(4)) || word == "END_STRUCT")) {
            finish_body(i);
            parts.push_back({name("end"), false, i + 1, "", container()});
            open.pop_back();
        }
    }
    return parts;
}

namespace {
struct Place {
    int unit = 0;
    bool is_logic = true;  // not a declaration
};
}  // namespace

static std::vector<Place> places_of(const Lines& lines) {
    std::vector<Place> places;
    Place now;
    for (View line : lines) {
        const Text word = first_word(trim(line));
        const bool begins = begins_unit(trim(line));
        if (begins) ++now.unit;
        if (begins_variables(trim(line)) || word == "TYPE") now.is_logic = false;
        places.push_back({now.unit, now.is_logic && !begins});
        if (word == "END_VAR" || word == "END_TYPE") now.is_logic = true;
        if (word.starts_with("END_") && is_unit(word.substr(4))) ++now.unit;
    }
    places.push_back(now);
    return places;
}

bool touch_the_same_logic(View base, const std::vector<View>& sides, const Text& path) {
    const bool is_basic = capitals(fs::path(path).extension().string()) == ".AB";
    const Text whole = capitals(base);
    auto has_parts = [&](const Text& name) { return whole.contains(name + "."); };  // a function block, not a function
    auto names_of = [&](View line) { return names_in(capitals(without_comments(line, is_basic)), has_parts); };
    const Lines lines = split_lines(base);
    const std::vector<Place> places = places_of(lines);
    std::map<int, std::vector<std::set<Text>>> touched;  // by unit, for each side
    for (size_t side = 0; side < sides.size(); ++side) {
        const Lines changed = split_lines(sides[side]);
        for (const Edit& edit : edits_between(lines, changed)) {
            auto adds_unit = std::ranges::any_of(edit.lines, [](View line) { return begins_unit(trim(line)); });
            if (!places[edit.start].is_logic || (adds_unit && edit.start == edit.end)) continue;
            auto& names = touched[places[edit.start].unit];
            names.resize(sides.size());
            for (size_t i = edit.start; i < edit.end; ++i) names[side].merge(names_of(lines[i]));
            for (View line : edit.lines) names[side].merge(names_of(line));
        }
    }
    for (auto& [unit, names] : touched)
        for (size_t one = 0; one < names.size(); ++one)
            for (size_t other = one + 1; other < names.size(); ++other)
                if (share_operands(names[one], names[other])) return true;
    return false;
}

// Safety

static void collect_safety(const Node& node, Text& found) {
    const Node* attributes = node.child("attributes");
    const Node* kind = attributes ? attributes->child("Class") : nullptr;
    const Node* type = attributes ? attributes->child("Type") : nullptr;
    const bool is_safe_module = type && (type->text.starts_with("Type=\"X20S") || type->text.starts_with("Type=\"X67S")) && type->text[10] != 'M';
    if ((kind && kind->text == "Class=\"Safety\"") || is_safe_module || node.name.starts_with("SafetyInfo") || node.name.starts_with("SafetySignature"))
        found += node.text;
    else
        for (const Node& child : node.children) collect_safety(child, found);
}

// Project files that only the vendor's tool can read: TIA Portal (.ap15 to .ap21, its archives and the PEData database
// that holds the blocks) and Studio 5000 (.ACD). Export them to text, such as SIMATIC ML or L5X, to work with them here.
static bool is_closed_project(const Text& path) {
    const Text extension = capitals(fs::path(path).extension().string());
    const auto numbered = [&](View start) {
        return extension.starts_with(start) && extension.size() > start.size() &&
               std::ranges::all_of(extension.substr(start.size()), [](unsigned char c) { return std::isdigit(c); });
    };
    return extension == ".ACD" || extension == ".PLF" || numbered(".AP") || numbered(".ZAP");
}

bool changes_safety(View before, View after, const Text& path) {
    static const std::set<Text> SAFETY_FILES = {".SAL", ".SDS", ".SPLC", ".TCSPPOU"};  // TwinSAFE
    if (before == after) return false;
    if (SAFETY_FILES.contains(capitals(fs::path(path).extension().string()))) return true;
    if (path.contains("mappSafety") || path.contains("SafeDESIGNER")) return true;  // B&R
    if (is_closed_project(path)) return true;  // Jobs can not see inside, so it can not rule out a safety program
    const std::set<PlcFile> kinds = {plc_file(before, path), plc_file(after, path)};  // a damaged file may say nothing
    if (kinds.contains(PlcFile::ROCKWELL) || kinds.contains(PlcFile::AUTOMATION_STUDIO)) {
        Text old_part, new_part;
        const Text old_text = without_numbers(before), new_text = without_numbers(after);
        auto old_tree = read_xml(old_text), new_tree = read_xml(new_text);
        if (old_tree) collect_safety(*old_tree, old_part);
        if (new_tree) collect_safety(*new_tree, new_part);
        return old_part != new_part || (!old_tree && !before.empty()) || (!new_tree && !after.empty());
    }
    auto is_fail_safe = [](View text) { return text.contains("<ProgrammingLanguage>F_") || text.contains("_SAFE</ProgrammingLanguage>"); };
    return kinds.contains(PlcFile::OTHER) && (is_fail_safe(before) || is_fail_safe(after));
}

// Rockwell's numbers

static constexpr View MARK = " Number=\"#\"";

static size_t next_numbered(View text, size_t from) {
    return std::min(text.find("<Rung Number=\"", from), text.find("<Line Number=\"", from));
}

Text without_numbers(View rockwell) {
    Text result;
    size_t at = 0;
    for (size_t next; (next = next_numbered(rockwell, at)) != View::npos;) {
        result += rockwell.substr(at, next + 5 - at);
        result += MARK;
        at = rockwell.find('"', next + 14) + 1;
    }
    return result + Text(rockwell.substr(at));
}

Text with_numbers(View rockwell) {
    Text result;
    size_t at = 0, number = 0;
    for (size_t next; (next = next_numbered(rockwell, at)) != View::npos;) {
        View between = rockwell.substr(at, next - at);
        if (between.contains("Content")) number = 0;  // another routine began
        result += between;
        result += rockwell.substr(next, 5);
        result += " Number=\"" + std::to_string(number++) + "\"";
        at = next + 5 + MARK.size();
    }
    return result + Text(rockwell.substr(at));
}

}  // namespace jobs
