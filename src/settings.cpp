#include "settings.hpp"

#include <algorithm>
#include <charconv>

namespace jobs {

namespace {
class SettingsParser {
public:
    explicit SettingsParser(View text) : text_(text) {}

    Settings parse() {
        Settings settings;
        Table* table = &settings.top;
        for (skip(true); at_ < text_.size(); skip(true)) {
            if (accept("[[")) {
                Text name = key();
                expect("]]");
                table = &settings.tables.emplace_back(name, Table{}).second;
            } else {
                Text name = key();
                skip(false);
                expect("=");
                skip(false);
                if (!table->emplace(name, value()).second) fail("'" + name + "' is set twice");
            }
            skip(false);
            if (at_ < text_.size() && text_[at_] != '\n') fail("unexpected text after a value");
        }
        return settings;
    }

private:
    [[noreturn]] void fail(const Text& problem) const {
        auto line = 1 + std::ranges::count(text_.substr(0, at_), '\n');
        throw Error("line " + std::to_string(line) + ": " + problem);
    }

    void skip(bool line_feeds) {
        while (at_ < text_.size()) {
            char c = text_[at_];
            if (c == '#') at_ = std::min(text_.find('\n', at_), text_.size());
            else if (c == ' ' || c == '\t' || c == '\r' || (line_feeds && c == '\n')) ++at_;
            else return;
        }
    }

    bool accept(View expected) {
        if (!text_.substr(at_).starts_with(expected)) return false;
        at_ += expected.size();
        return true;
    }
    void expect(View expected) {
        if (!accept(expected)) fail("expected " + Text(expected));
    }

    Text key() {
        size_t start = at_;
        while (at_ < text_.size() && (is_word(text_[at_]) || text_[at_] == '-')) ++at_;
        if (start == at_) fail("expected a name");
        return Text(text_.substr(start, at_ - start));
    }

    Value value() {
        char c = at_ < text_.size() ? text_[at_] : '\0';
        if (c == '"' || c == '\'') return text();
        if (accept("[")) return list();
        size_t end = std::min(text_.find_first_of(" \t\r\n#", at_), text_.size());
        View word = text_.substr(at_, end - at_);
        if (word == "true" || word == "false") return at_ = end, word == "true";
        long number = 0;
        auto [stopped, problem] = std::from_chars(word.begin(), word.end(), number);
        if (word.empty() || problem != std::errc() || stopped != word.end()) fail("cannot read this value");
        return at_ = end, number;
    }

    Texts list() {
        Texts items;
        for (skip(true); !accept("]"); skip(true)) {
            if (at_ >= text_.size() || (text_[at_] != '"' && text_[at_] != '\'')) fail("a list may hold only texts");
            items.push_back(text());
            skip(true);
            if (!accept(",")) {
                expect("]");
                break;
            }
        }
        return items;
    }

    Text text() {
        char quote = text_[at_++];
        if (text_.substr(at_).starts_with(Text(2, quote))) fail("texts over several lines are not supported");
        Text found;
        while (at_ < text_.size() && text_[at_] != quote && text_[at_] != '\n') {
            char c = text_[at_++];
            if (c == '\\' && quote == '"') {
                size_t known = View("\"\\nt").find(at_ < text_.size() ? text_[at_++] : '\0');
                if (known == View::npos) fail("unknown escape in a text");
                c = "\"\\\n\t"[known];
            }
            found += c;
        }
        expect(Text(1, quote));
        return found;
    }

    View text_;
    size_t at_ = 0;
};
}  // namespace

Settings parse_settings(View text) { return SettingsParser(text).parse(); }

}  // namespace jobs
