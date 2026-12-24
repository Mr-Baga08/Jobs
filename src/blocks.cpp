#include "blocks.hpp"

#include <algorithm>
#include <set>

#include "plc.hpp"

namespace jobs {

using Words = std::set<View>;
static const Words CONTAINERS = {"class", "interface", "impl", "trait", "namespace"};
static const Words DEFINITIONS = {"function", "class", "interface", "type", "enum", "struct", "union", "fn", "func", "fun",
                                  "impl", "trait", "namespace", "import", "use", "using", "def", "from"};
static const Words IMPORTS = {"import", "use", "using", "from"};
static const Words KINDS = {"class", "interface", "struct", "enum", "trait", "type", "union"};
static const Words CONTROL = {"if", "for", "foreach", "while", "switch", "try", "do", "else", "with", "match"};
static const Words PYTHON_CONTINUES = {"else", "elif", "except", "finally"};

// Reading one statement, given as code on a single line

static View first_word(View statement) {
    size_t size = 0;
    while (size < statement.size() && is_word(statement[size])) ++size;
    return statement.substr(0, size);
}

// The word from `wanted` that a statement begins with, after words such as "export" or "static". Empty if there is none.
static View keyword(View statement, const Words& wanted) {
    while (true) {
        View word = first_word(statement);
        if (word.empty() || wanted.contains(word)) return word;
        if (!statement.substr(word.size()).starts_with(' ')) return {};
        statement.remove_prefix(word.size() + 1);
    }
}

static bool is_test_call(View statement) {
    return statement.starts_with("it(") || statement.starts_with("test(") || statement.starts_with("describe(");
}

static bool is_container(View statement) {
    return statement.ends_with("{") && (!keyword(statement, CONTAINERS).empty() || statement.starts_with("describe(") ||
                                        statement.starts_with("extern \"C\""));
}

// A C macro that stands alone, such as BEGIN_DECLARATIONS
static bool is_bare_macro(View statement) {
    return std::ranges::all_of(statement, [](unsigned char c) { return std::isupper(c) || std::isdigit(c) || c == '_'; });
}

// const name = (...) => ..., or const name = function ...
static bool is_named_function(View statement) {
    if (statement.starts_with("export ")) statement.remove_prefix(7);
    if (!statement.starts_with("const ") && !statement.starts_with("let ")) return false;
    size_t equals = statement.find(" = ");
    if (equals == View::npos) return false;
    View value = statement.substr(equals + 3);
    if (value.starts_with("async ")) value.remove_prefix(6);
    return first_word(value) == "function" || (value.starts_with('(') && value.contains("=>")) ||
           value.substr(first_word(value).size()).starts_with(" =>");
}

// type name(...) { ... }
static bool is_plain_function(View statement) {
    size_t bracket = statement.find('(');
    return bracket != View::npos && bracket > 0 && statement.ends_with('}') && !CONTROL.contains(first_word(statement)) &&
           std::ranges::all_of(statement.substr(0, bracket), [](char c) { return is_word(c) || View(" *&:<>,~[]").contains(c); });
}

static Text title(View statement, bool movable) {
    View word = keyword(statement, IMPORTS);
    if (statement.starts_with('#') || (movable && !word.empty() && statement.starts_with(word))) return Text(statement);
    if (is_test_call(statement)) return trim(statement.substr(0, statement.find('{')));
    if (statement.starts_with("typedef ")) {  // named at its end
        size_t end = statement.find_last_not_of("; ") + 1, start = end;
        while (start > 0 && is_word(statement[start - 1])) --start;
        return "typedef " + Text(statement.substr(start, end - start));
    }
    if (!movable && !statement.contains('=')) return Text(statement);
    size_t from = statement.starts_with("func (") ? statement.find(") ") + 1 : 0;  // a Go method names its type first
    Text heading = trim(statement.substr(0, statement.find_first_of("({=;", std::min(from, statement.size()))));
    return heading.empty() ? Text(statement) : heading;
}

// The identifier that a movable block with this title defines, if any.
static Text defined_by(View title) {
    if (title.starts_with('#') || is_test_call(title) || !keyword(title, IMPORTS).empty()) return "";
    if (View kind = keyword(title, KINDS); !kind.empty()) {
        View name = title.substr(static_cast<size_t>(kind.end() - title.begin()));
        if (name.starts_with(' ')) return Text(first_word(name.substr(1)));
    }
    size_t start = title.size();
    while (start > 0 && is_word(title[start - 1])) --start;
    return Text(title.substr(start));
}

// Java and TypeScript annotations say nothing about what a statement is called.
static View without_annotations(View statement) {
    while (statement.starts_with('@')) {
        size_t end = 1 + first_word(statement.substr(1)).size();
        if (statement.substr(end).starts_with('(')) end = std::min(statement.find(')', end), statement.size() - 1) + 1;
        if (!statement.substr(end).starts_with(' ')) return statement;
        statement.remove_prefix(end + 1);
    }
    return statement;
}

static Text statement_of(const std::vector<ScannedLine>& lines, size_t start, size_t end) {
    Text statement;
    for (size_t i = start; i < end; ++i)
        if (!lines[i].code.empty()) statement += (statement.empty() ? "" : " ") + lines[i].code;
    return statement;
}

// Python: a statement begins where the indentation says so

namespace {
class PythonDivider {
public:
    explicit PythonDivider(const std::vector<ScannedLine>& lines) : lines_(lines) {}

    std::vector<Part> divide() {
        members(0, lines_.size(), "");
        return std::move(parts_);
    }

private:
    bool begins(size_t line, size_t indent) const {
        const ScannedLine& it = lines_[line];
        return !it.continues && !it.code.empty() && it.indent == indent && !PYTHON_CONTINUES.contains(first_word(it.code));
    }

    // Divide the statements in lines [start, end), all indented like the first of them.
    void members(size_t start, size_t end, const Text& prefix) {
        while (start < end && lines_[start].code.empty()) ++start;
        const size_t indent = start < end ? lines_[start].indent : 0;
        while (start < end) {
            size_t heading = start;  // the line after any decorators
            while (heading + 1 < end && (lines_[heading].code.starts_with('@') || lines_[heading].continues)) ++heading;
            size_t next = heading + 1;
            while (next < end && !begins(next, indent)) ++next;
            add(start, heading, next, prefix);
            start = next;
        }
    }

    void add(size_t start, size_t heading, size_t end, const Text& prefix) {
        while (end > start && lines_[end - 1].code.empty()) --end;  // blank lines belong to what follows
        Text statement = statement_of(lines_, heading, end);
        View word = keyword(statement, DEFINITIONS);
        Text defines = word == "def" || word == "class" ? defined_name(statement, word) : "";
        const Text container = prefix.substr(0, prefix.empty() ? 0 : prefix.size() - 1);
        Text name = prefix + (!defines.empty() ? Text(word) + " " + defines : word.empty() ? assigned_name(statement) : statement);
        if (word != "class" || lines_[end - 1].indent == lines_[heading].indent)
            return void(parts_.push_back({name, !word.empty(), end, defines, container}));
        size_t body = heading + 1;
        while (body < end && (lines_[body].continues || lines_[body].code.empty())) ++body;
        size_t last = body;
        while (last > heading + 1 && lines_[last - 1].code.empty()) --last;
        parts_.push_back({name, true, last, defines, container});
        members(body, end, name + "/");
    }

    static Text defined_name(View statement, View word) {
        return Text(first_word(trim(statement.substr(statement.find(word) + word.size()))));
    }

    static Text assigned_name(View statement) {
        View rest = statement.substr(first_word(statement).size());
        bool plain = rest.starts_with(" = ") || (rest.starts_with(": ") && !CONTROL.contains(first_word(statement)));
        return Text(plain ? first_word(statement) : statement);
    }

    const std::vector<ScannedLine>& lines_;
    std::vector<Part> parts_;
};
}  // namespace

// Other languages: a statement ends where its brackets are closed

namespace {
class BracketDivider {
public:
    BracketDivider(const std::vector<ScannedLine>& lines, bool semicolons) : lines_(lines), semicolons_(semicolons) {}

    std::optional<std::vector<Part>> divide() {
        std::optional<size_t> start;
        for (size_t i = 0; i < lines_.size(); ++i) {
            if (lines_[i].code.empty()) continue;
            if (!start) start = i;
            if (take(*start, i)) start.reset();
        }
        if (start || !open_.empty()) return std::nullopt;
        return std::move(parts_);
    }

private:
    // Add lines [start, end] if they are complete. A container gives its heading, its members and its end.
    bool take(size_t start, size_t end) {
        const int level = static_cast<int>(open_.size()), depth = lines_[end].depth;
        Text whole = statement_of(lines_, start, end + 1);
        View statement = without_annotations(whole);
        if (depth < level) {
            parts_.push_back({prefix() + "end", false, end + 1, "", open_.back()});
            open_.pop_back();
            return depth == level - 1;
        }
        if (depth > level && is_container(statement)) {
            add(title(statement, true), true, end);
            open_.push_back(parts_.back().name);
            return true;
        }
        if (depth != level || !is_complete(end, whole)) return false;
        bool movable = !keyword(statement, DEFINITIONS).empty() || statement.starts_with("#include") || is_test_call(statement) ||
                       is_named_function(statement) || ((semicolons_ || level > 0) && is_plain_function(statement));
        add(title(statement, movable), movable, end);
        return true;
    }

    void add(const Text& title, bool movable, size_t line) {
        parts_.push_back({prefix() + title, movable, line + 1, movable ? defined_by(title) : "", open_.empty() ? "" : open_.back()});
    }

    bool is_complete(size_t line, View statement) const {
        const Text& code = lines_[line].code;
        if (statement.starts_with('#') && !statement.starts_with("#[")) return !code.ends_with('\\');
        if (semicolons_) return code.ends_with(';') || code.ends_with('}') || is_bare_macro(statement);
        size_t next = line + 1;
        while (next < lines_.size() && lines_[next].code.empty()) ++next;
        bool goes_on = next < lines_.size() && View("{.?:&|=+-*/),").contains(lines_[next].code[0]);
        return !goes_on && !code.starts_with('@');
    }

    Text prefix() const { return open_.empty() ? "" : open_.back() + "/"; }

    const std::vector<ScannedLine>& lines_;
    bool semicolons_;
    std::vector<Part> parts_;
    Texts open_;  // the containers around the current line
};
}  // namespace

std::optional<Blocks> divide(View text, const Text& path) {
    auto language = language_of(path);
    if (!language || text.contains('\r') || (!text.empty() && !text.ends_with('\n'))) return std::nullopt;
    auto lines = scan(text, *language);
    if (!lines) return std::nullopt;
    auto parts = language->structured_text ? divide_structured_text(*lines)
                 : language->python         ? PythonDivider(*lines).divide()
                                            : BracketDivider(*lines, language->semicolons).divide();
    if (!parts) return std::nullopt;

    Blocks blocks;
    std::set<Text> taken;
    size_t line = 0, start = 0, at = 0;
    parts->push_back({"end", false, lines->size()});
    for (Part& part : *parts) {
        for (; line < part.last_line; ++line) at = text.find('\n', at) + 1;
        while (!taken.insert(part.name).second) part.name += "'";  // defined twice, such as a property and its setter
        blocks.push_back({part.name, text.substr(start, at - start), part.movable, part.defines, part.container});
        start = at;
    }
    return blocks;
}

}  // namespace jobs
