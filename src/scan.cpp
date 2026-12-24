#include "scan.hpp"

#include <map>

namespace jobs {

std::optional<Language> language_of(const Text& path) {
    static const Language c{.semicolons = true, .preprocessor = true}, plc{.structured_text = true}, basic{.structured_text = true, .basic = true}, java{.semicolons = true};
    static const Language script{.javascript = true}, markup{.javascript = true, .markup = true}, lines{};
    static const std::map<Text, Language> known = {
        {".py", {.python = true, .hash_comments = true}},
        {".c", c}, {".h", c}, {".cc", c}, {".cpp", c}, {".hpp", c}, {".cs", c},
        {".java", java}, {".php", {.semicolons = true, .hash_comments = true}},
        {".rs", {.semicolons = true, .lifetimes = true}},
        {".js", markup}, {".mjs", script}, {".ts", script}, {".jsx", markup}, {".tsx", markup},
        {".go", {.javascript = true}}, {".kt", lines}, {".swift", lines},
        {".st", plc}, {".scl", plc}, {".awl", plc}, {".udt", plc}, {".iecst", plc},
        {".ab", basic}, {".var", plc}, {".typ", plc}, {".fun", plc}, {".iom", plc}, {".vvm", plc}, {".per", plc},
    };
    auto found = known.find(fs::path(path).extension().string());
    return found == known.end() ? std::nullopt : std::optional(found->second);
}

namespace {
class Scanner {
public:
    Scanner(View text, const Language& language) : text_(text), language_(language) {}

    std::optional<std::vector<ScannedLine>> scan() {
        lines_.emplace_back();
        while (at_ < text_.size() && valid_) step();
        if (!valid_ || depth_ != 0) return std::nullopt;
        lines_.pop_back();  // the empty one after the last line feed
        return std::move(lines_);
    }

private:
    bool here(View expected) const { return text_.substr(at_).starts_with(expected); }
    char peek(size_t ahead) const { return at_ + ahead < text_.size() ? text_[at_ + ahead] : '\0'; }

    void step() {
        char c = text_[at_];
        if (c == '\n') return finish_line(lines_.back().code.ends_with('\\'));
        if (language_.basic && c == ';') return skip_to_line_end();
        if (language_.hash_comments && c == '#') return skip_to_line_end();
        if (!language_.python && here("//") && !is_address()) return skip_to_line_end();
        if (!language_.python && here("/*")) return skip_comment("*/");
        if (language_.structured_text && here("(*")) return skip_comment("*)");
        if (language_.preprocessor && c == '#' && trim(lines_.back().code).empty()) return take_directive();
        if (language_.preprocessor && here("R\"")) return take_raw_text();
        if (c == '"' || c == '`' || (c == '\'' && is_quote())) return take_quoted(c);
        if (language_.javascript && c == '/' && starts_pattern()) return take_pattern();
        if (View("([{").contains(c)) ++depth_;
        if (View(")]}").contains(c) && --depth_ < 0) valid_ = false;
        take(1);
    }

    void take(size_t size) {
        for (; size > 0 && at_ < text_.size(); --size, ++at_) {
            if (text_[at_] == '\n') finish_line(true), --at_;
            else lines_.back().code += text_[at_];
        }
    }

    void finish_line(bool next_continues) {
        ScannedLine& line = lines_.back();
        line.indent = std::min(line.code.find_first_not_of(" \t"), line.code.size());
        line.code = trim(line.code);
        line.depth = depth_;
        lines_.emplace_back().continues = next_continues || depth_ > 0;
        ++at_;
    }

    void skip_to_line_end() { at_ = std::min(text_.find('\n', at_), text_.size()); }

    void skip_comment(View mark) {
        size_t end = text_.find(mark, at_ + 2);
        if (end == View::npos) return void(valid_ = false);
        while (at_ < end) {
            if (text_[at_] == '\n') finish_line(lines_.back().continues && lines_.back().code.empty());
            else ++at_;
        }
        at_ = end + 2;
    }

    void take_directive() {
        size_t end = at_;
        do end = std::min(text_.find('\n', end + 1), text_.size());
        while (end < text_.size() && text_[end - 1] == '\\');
        take(end - at_);
    }

    bool is_address() const { return language_.markup && at_ > 0 && text_[at_ - 1] == ':'; }  // https://

    bool is_quote() const {
        if (language_.lifetimes) return peek(1) == '\\' || peek(2) == '\'';
        if (language_.preprocessor && is_inside_number()) return false;  // 1'000
        return !language_.markup || text_.substr(at_ + 1, text_.find('\n', at_) - at_).contains('\'');
    }

    bool is_inside_number() const {
        size_t start = at_;
        while (start > 0 && (is_word(text_[start - 1]) || text_[start - 1] == '\'')) --start;
        return start < at_ && std::isdigit(static_cast<unsigned char>(text_[start]));
    }

    // C++: R"mark( anything )mark"
    void take_raw_text() {
        size_t open = text_.find('(', at_);
        Text end = ")" + Text(text_.substr(at_ + 2, open - at_ - 2)) + "\"";
        size_t close = text_.find(end, at_);
        if (open == View::npos || close == View::npos) valid_ = false;
        else take(close + end.size() - at_);
    }

    void take_quoted(char quote) {
        Text end(1, quote);
        if (language_.python && peek(1) == quote && peek(2) == quote) end = Text(3, quote);
        bool many_lines = end.size() == 3 || quote == '`' || language_.lifetimes;
        size_t i = at_ + end.size();
        while (i < text_.size() && !text_.substr(i).starts_with(end)) {
            if (text_[i] == '\n' && !many_lines) return void(valid_ = false);
            i += text_[i] == (language_.structured_text ? '$' : '\\') ? 2 : 1;
        }
        if (i >= text_.size()) valid_ = false;
        else take(i + end.size() - at_);
    }

    bool starts_pattern() const {
        Text before = trim(lines_.back().code);
        return before.empty() || View("(,=:[!&|?{};").contains(before.back()) || before.ends_with("return");
    }

    void take_pattern() {
        bool in_set = false;
        for (size_t i = at_ + 1; i < text_.size() && text_[i] != '\n'; ++i) {
            if (text_[i] == '\\') ++i;
            else if (text_[i] == '[') in_set = true;
            else if (text_[i] == ']') in_set = false;
            else if (text_[i] == '/' && !in_set) return take(i + 1 - at_);
        }
        take(1);  // it was a division after all
    }

    View text_;
    const Language& language_;
    std::vector<ScannedLine> lines_;
    size_t at_ = 0;
    int depth_ = 0;
    bool valid_ = true;
};
}  // namespace

std::optional<std::vector<ScannedLine>> scan(View text, const Language& language) { return Scanner(text, language).scan(); }

}  // namespace jobs
