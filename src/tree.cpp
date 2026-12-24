#include "tree.hpp"

#include <charconv>
#include <set>

namespace jobs {

static constexpr int DEEPEST = 200;
static constexpr View BLANKS = " \t\r\n";

const Node* Node::child(View wanted) const {
    for (const Node& node : children)
        if (node.name == wanted) return &node;
    return nullptr;
}

namespace {
struct Unreadable {};

// What reading both formats needs. It stops by throwing, which never leaves this file.
class Reader {
public:
    explicit Reader(View text) : text_(text) {}

protected:
    bool here(View expected) const { return text_.substr(at_).starts_with(expected); }
    View since(size_t start) const { return text_.substr(start, at_ - start); }

    View blanks() {
        size_t start = at_;
        at_ = std::min(text_.find_first_not_of(BLANKS, at_), text_.size());
        return since(start);
    }
    void expect(View expected) {
        if (!here(expected)) throw Unreadable();
        at_ += expected.size();
    }
    void pass(View end) {  // go on until after `end`
        size_t found = text_.find(end, at_);
        if (found == View::npos) throw Unreadable();
        at_ = found + end.size();
    }
    void require_end() {
        if (at_ != text_.size()) throw Unreadable();
    }
    static void limit(int depth) {
        if (depth > DEEPEST) throw Unreadable();
    }

    View text_;
    size_t at_ = 0;
};

class JsonReader : Reader {
public:
    using Reader::Reader;

    Node read() {
        Node file{.kind = Node::LIST, .text = text_, .head = blanks()};
        size_t start = at_;
        file.children.push_back(value(start, 0));
        file.last_gap = blanks();
        require_end();
        return file;
    }

private:
    // `start` is where the text of this node begins, which is its key if it has one.
    Node value(size_t start, int depth) {
        limit(depth);
        if (here("{")) return container(start, Node::SET, "}", depth);
        if (here("[")) return container(start, Node::LIST, "]", depth);
        if (here("\"")) string();
        else {
            size_t from = at_;
            at_ = std::min(text_.find_first_of(" \t\r\n,]}", at_), text_.size());
            if (since(from).empty() || !View("-0123456789tfn").contains(text_[from])) throw Unreadable();
        }
        return {.text = since(start)};
    }

    Node container(size_t start, Node::Kind kind, View end, int depth) {
        ++at_;
        Node node{.kind = kind, .text = {}, .head = since(start)};
        std::set<Text> keys;
        for (View gap = blanks(); !here(end); gap = blanks()) {
            if (!node.children.empty()) expect(","), gap = blanks();
            node.children.push_back(kind == Node::SET ? member(depth) : value(at_, depth + 1));
            Node& child = node.children.back();
            child.gap = gap;
            if (kind == Node::LIST) child.name = name_of(child);
            else if (!keys.insert(child.name).second) throw Unreadable();
        }
        node.last_gap = text_.substr(0, at_);
        node.last_gap.remove_prefix(node.last_gap.find_last_not_of(BLANKS) + 1);
        size_t tail = at_;
        ++at_;
        node.tail = since(tail);
        node.text = since(start);
        return node;
    }

    Node member(int depth) {
        size_t start = at_;
        string();
        Text key = unquote(since(start));
        blanks(), expect(":"), blanks();
        Node node = value(start, depth + 1);
        node.name = key;
        return node;
    }

    void string() {
        for (expect("\""); !here("\""); ++at_) {
            if (here("\\")) ++at_;
            if (at_ >= text_.size() || text_[at_] == '\n') throw Unreadable();
        }
        ++at_;
    }

    // Ignition names a component in "meta" and a tag directly.
    static Text name_of(const Node& item) {
        const Node* meta = item.child("meta");
        const Node* name = (meta ? *meta : item).child("name");
        return name && name->kind == Node::VALUE ? Text(name->text) : "";
    }
};

class XmlReader : Reader {
public:
    using Reader::Reader;

    Node read() {
        while (blanks(), here("\xEF\xBB\xBF") || here("<?") || here("<!")) {
            if (here("<!DOCTYPE")) throw Unreadable();
            if (here("<!")) pass("-->");
            else if (here("<?")) pass("?>");
            else at_ += 3;
        }
        Node file{.kind = Node::LIST, .text = text_, .head = since(0)};
        file.children.push_back(element(0));
        file.last_gap = blanks();
        require_end();
        return file;
    }

private:
    Node element(int depth) {
        limit(depth);
        size_t start = at_;
        expect("<");
        View tag = word();
        Node attributes = read_attributes(start);
        Node node{.kind = Node::LIST, .name = Text(tag), .text = attributes.text};
        if (const Node* name = attributes.child("Name")) node.name += " " + Text(name->text);
        else if (const Node* id = attributes.child("ID")) node.name += " " + Text(id->text);
        const bool is_empty = attributes.tail == "/>";
        node.children.push_back(std::move(attributes));
        if (is_empty) return node;
        for (node.last_gap = blanks(); !here("</"); node.last_gap = blanks()) {
            node.children.push_back(content(depth));
            node.children.back().gap = node.last_gap;
        }
        size_t tail = at_;
        expect("</"), expect(tag), blanks(), expect(">");
        node.tail = since(tail);
        node.text = since(start);
        name_only_children(node);
        const bool lists_a_file = (tag == "File" || tag == "Object") && node.children.size() == 2;  // B&R: <File>Motor.var</File>
        if (lists_a_file) node.name += " " + Text(node.children.back().text);
        return node;
    }

    Node content(int depth) {
        size_t start = at_;
        if (here("<![CDATA[")) pass("]]>");
        else if (here("<!--")) pass("-->");
        else if (here("<")) return element(depth + 1);
        else {
            at_ = text_.find('<', at_);
            if (at_ == View::npos) throw Unreadable();
            at_ = text_.find_last_not_of(BLANKS, at_ - 1) + 1;
        }
        return {.text = since(start)};
    }

    Node read_attributes(size_t start) {
        Node node{.kind = Node::SET, .name = "attributes", .text = {}, .head = since(start)};
        for (View gap = blanks(); !here(">") && !here("/>"); gap = blanks()) {
            size_t from = at_;
            Text name(word());
            expect("=\""), pass("\"");
            if (gap.empty() || node.child(name)) throw Unreadable();
            node.children.push_back({.name = name, .text = since(from), .gap = gap});
        }
        size_t tail = at_;
        at_ += here(">") ? 1 : 2;
        node.tail = since(tail);
        node.text = since(start);
        return node;
    }

    View word() {
        size_t start = at_;
        while (at_ < text_.size() && (is_word(text_[at_]) || View(".:-").contains(text_[at_]))) ++at_;
        if (start == at_) throw Unreadable();
        return since(start);
    }

    // Children without a Name are only called by their tag if there is one of them.
    static void name_only_children(Node& node) {
        std::multiset<Text> names;
        for (const Node& child : node.children) names.insert(child.name);
        for (Node& child : node.children)
            if (names.count(child.name) > 1 && !child.name.contains(' ')) child.name.clear();
    }
};
}  // namespace

template <typename Format>
static std::optional<Node> read(View text) {
    try {
        return Format(text).read();
    } catch (const Unreadable&) {
        return std::nullopt;
    }
}

std::optional<Node> read_json(View text) { return read<JsonReader>(text); }
std::optional<Node> read_xml(View text) { return read<XmlReader>(text); }

// Text in quotes

static constexpr View ESCAPED = "\"\\\n\t\r\b\f", LETTERS = "\"\\ntrbf";

Text unquote(View json_string) {
    Text text;
    for (size_t i = 1; i + 1 < json_string.size(); ++i) {
        unsigned code = 0;
        View digits = json_string.substr(std::min(i + 2, json_string.size()), 4);
        if (json_string[i] != '\\') text += json_string[i];
        else if (size_t letter = LETTERS.find(json_string[++i]); letter != View::npos) text += ESCAPED[letter];
        else if (json_string[i] == 'u' && std::from_chars(digits.data(), digits.data() + digits.size(), code, 16).ec == std::errc() && code < 0x80)
            text += static_cast<char>(code), i += 4;
        else text += '\\', text += json_string[i];
    }
    return text;
}

Text quote(View text) {
    Text quoted = "\"";
    for (char c : text) {
        static constexpr View DIGITS = "0123456789abcdef";
        if (size_t letter = ESCAPED.find(c); letter != View::npos) quoted += '\\', quoted += LETTERS[letter];
        else if (View("<>&='").contains(c)) quoted += "\\u00", quoted += DIGITS[c >> 4], quoted += DIGITS[c & 15];
        else quoted += c;
    }
    return quoted + "\"";
}

}  // namespace jobs
