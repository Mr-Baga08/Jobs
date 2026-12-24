#include "document.hpp"

#include <algorithm>
#include <ctime>
#include <map>
#include <set>

#include "plc.hpp"
#include "tree.hpp"

namespace jobs {

using Nodes = std::vector<const Node*>;
using Answer = std::optional<Text>;
static constexpr View OPEN = "<![CDATA[", CLOSE = "]]>";

// The one value that sides changed something to, or the old value. Nothing if they disagree.
static std::optional<View> agree(View before, const Nodes& sides, View Node::* part) {
    std::set<View> changed;
    for (const Node* side : sides) changed.insert(side->*part);
    changed.erase(before);
    if (changed.size() > 1) return std::nullopt;
    return changed.empty() ? before : *changed.begin();
}

// Who saved a file last, and when, says nothing about the work in it. The newest wins.
static bool is_bookkeeping(const Text& name) {
    static const std::set<Text> NAMES = {"lastModification", "lastModificationSignature", "ExportDate", "LastModifiedDate",
                                         "EditedDate", "EditedBy", "LineIds"};
    return NAMES.contains(name.substr(0, name.find(' ')));
}

// A time that can be compared as text.
static Text time_in(View text) {
    size_t at = text.find("\"timestamp\"");
    if (at != View::npos) return Text(text.substr(at));
    std::tm time{};
    size_t quote = text.find('"');
    if (quote == View::npos || !strptime(Text(text.substr(quote + 1)).c_str(), "%a %b %d %H:%M:%S %Y", &time)) return "";
    char sortable[20];
    return {sortable, std::strftime(sortable, sizeof sortable, "%Y%m%d%H%M%S", &time)};
}

static Text newest(const std::set<View>& versions) {
    return Text(*std::ranges::max_element(versions, {}, [](View text) { return std::pair(time_in(text), text); }));
}

namespace {
// The children of one version, by a name that is unique among them.
struct Children {
    std::vector<std::pair<Text, const Node*>> in_order;
    std::map<Text, const Node*> by_name;
};

class DocumentUniter {
public:
    explicit DocumentUniter(bool is_json) : is_json_(is_json) {}

    Answer unite(const Node& base, const Nodes& sides) const {
        std::set<View> edited;
        for (const Node* side : sides) edited.insert(side->text);
        edited.erase(base.text);
        if (edited.empty()) return Text(base.text);
        if (edited.size() == 1) return Text(*edited.begin());
        if (is_bookkeeping(base.name)) return newest(edited);
        if (base.kind == Node::VALUE) return unite_value(base, edited);
        if (std::ranges::any_of(sides, [&](const Node* side) { return side->kind != base.kind; })) return std::nullopt;
        auto head = agree(base.head, sides, &Node::head), tail = agree(base.tail, sides, &Node::tail);
        auto inside = head && tail ? unite_children(base, sides) : std::nullopt;
        return inside ? Answer(Text(*head) + *inside + Text(*tail)) : std::nullopt;
    }

private:
    // Scripts and structured text are code inside a value.
    Answer unite_value(const Node& base, const std::set<View>& edited) const {
        if (!is_json_) {
            auto is_code = [](View text) { return text.starts_with(OPEN) && text.contains('\n'); };
            if (!is_code(base.text) || !std::ranges::all_of(edited, is_code)) return std::nullopt;
            auto inside = [](View text) { return Text(text.substr(OPEN.size(), text.size() - OPEN.size() - CLOSE.size())); };
            auto united = unite_code(inside(base.text), edited, inside, "code.st");
            return united ? Answer(Text(OPEN) + *united + Text(CLOSE)) : std::nullopt;
        }
        const size_t start = base.text.find_last_of('"', base.text.find(": \"") + 2);  // after the key
        if (start == View::npos || !base.text.contains("\\n")) return std::nullopt;
        const View key = base.text.substr(0, start);
        bool safe = true;
        auto inside = [&](View text) {
            Text code = text.starts_with(key) ? unquote(text.substr(start)) : "";
            safe = safe && Text(key) + quote(code) == text;
            return code;
        };
        auto united = unite_code(inside(base.text), edited, inside, "script.py");
        return united && safe ? Answer(Text(key) + quote(*united)) : std::nullopt;
    }

    static Answer unite_code(const Text& base, const std::set<View>& edited, const auto& inside, const Text& path) {
        Texts sides;
        for (View text : edited) sides.push_back(inside(text));
        auto united = unite_texts(base, sides, path);
        return united ? Answer(united->text) : std::nullopt;
    }

    // Things without a name go by their place, or by what they hold if some side added or removed one.
    static std::vector<Children> name_children(const Nodes& versions) {
        std::set<size_t> sizes;
        for (const Node* version : versions)
            sizes.insert(std::ranges::count(version->children, Text(), &Node::name));
        std::vector<Children> named;
        for (const Node* version : versions) {
            Children& children = named.emplace_back();
            size_t place = 0;
            for (const Node& child : version->children) {
                Text name = !child.name.empty() ? child.name : sizes.size() == 1 ? "#" + std::to_string(place++) : "=" + Text(child.text);
                while (children.by_name.contains(name)) name += "'";
                children.by_name[name] = &child;
                children.in_order.emplace_back(name, &child);
            }
        }
        return named;
    }

    static bool is_unnamed(const Text& name) { return name.starts_with('#') || name.starts_with('=') || name.ends_with('\''); }

    struct Added {
        std::map<size_t, std::map<size_t, Texts>> places;  // place in the base -> side -> new names
        std::map<Text, Nodes> nodes;
    };

    static std::optional<Added> additions(const Children& base, const std::vector<Children>& sides, bool ordered) {
        std::map<Text, size_t> places;
        for (auto& [name, node] : base.in_order) places[name] = places.size() + 1;
        Added added;
        for (size_t side = 0; side < sides.size(); ++side) {
            size_t current = 0;
            for (auto& [name, node] : sides[side].in_order) {
                auto place = places.find(name);
                if (place != places.end()) {
                    if (ordered && place->second < current) return std::nullopt;  // it moved old things about
                    current = std::max(current, place->second);
                    continue;
                }
                added.nodes[name].push_back(node);
                added.places[current][side].push_back(name);
            }
        }
        return added;
    }

    // What sides add at one place, in an order that does not depend on who came first.
    static Texts names_at(Added& added, size_t place) {
        std::set<Texts> in_order;
        for (auto& [side, names] : added.places[place]) in_order.insert(names);
        Texts all;
        for (const Texts& names : in_order) all.insert(all.end(), names.begin(), names.end());
        return all;
    }

    // Something that sides gave the same name. Two settings are united, as if they started empty.
    Answer unite_added(const Nodes& nodes) const {
        const Node& first = *nodes.front();
        if (std::ranges::all_of(nodes, [&](const Node* node) { return node->text == first.text; })) return Text(first.text);
        return first.kind == Node::SET ? unite({.kind = Node::SET, .text = {}, .head = first.head, .tail = first.tail}, nodes) : std::nullopt;
    }

    // Whether the order in which two sides add at one place could matter.
    static bool order_matters(const std::map<size_t, Texts>& added) {
        std::set<Texts> different;
        for (auto& [side, names] : added) different.insert(names);
        return different.size() > 1 && std::ranges::any_of(different, [](const Texts& names) {
            return std::ranges::any_of(names, [](const Text& name) { return is_unnamed(name) || name.starts_with("Member ") || name.starts_with("Task "); });
        });
    }

    // Sides that removed the same thing must have put the same in its place.
    static bool replaced_differently(const Text& name, const std::vector<Children>& sides, const std::map<size_t, Texts>& added_before) {
        std::set<Texts> replacements;
        for (size_t side = 0; side < sides.size(); ++side) {
            auto own = added_before.find(side);
            if (!sides[side].by_name.contains(name)) replacements.insert(own == added_before.end() ? Texts() : own->second);
        }
        return replacements.size() > 1;
    }

    Answer unite_children(const Node& base, const Nodes& sides) const {
        Nodes versions = {&base};
        versions.insert(versions.end(), sides.begin(), sides.end());
        std::vector<Children> named = name_children(versions);
        const Children old = std::move(named.front());
        named.erase(named.begin());
        if (shares_logic(old, named)) return std::nullopt;
        const bool ordered = base.kind == Node::LIST;
        auto added = additions(old, named, ordered);
        if (!added) return std::nullopt;

        Text united;
        auto put = [&](View gap, View text) { united += (united.empty() || !is_json_ ? "" : ",") + Text(gap) + Text(text); };
        std::set<Text> placed;
        auto put_added = [&](size_t place) {
            if (ordered && order_matters(added->places[place])) return false;
            for (const Text& name : names_at(*added, place)) {
                if (!placed.insert(name).second) continue;
                auto text = unite_added(added->nodes[name]);
                if (!text) return false;
                put(added->nodes[name].front()->gap, *text);
            }
            return true;
        };
        if (!put_added(0)) return std::nullopt;
        for (size_t i = 0; i < old.in_order.size(); ++i) {
            auto& [name, node] = old.in_order[i];
            Nodes kept;
            for (const Children& side : named)
                if (auto found = side.by_name.find(name); found != side.by_name.end()) kept.push_back(found->second);
            if (kept.size() == named.size()) {
                auto text = unite(*node, kept);
                if (!text) return std::nullopt;
                put(agree(node->gap, kept, &Node::gap).value_or(node->gap), *text);
            } else {
                bool edited = std::ranges::any_of(kept, [&](const Node* side) { return side->text != node->text; });
                if (edited || (ordered && replaced_differently(name, named, added->places[i]))) return std::nullopt;
            }
            if (!put_added(i + 1)) return std::nullopt;
        }
        for (const Node* version : versions)
            if (version->children.empty() == united.empty()) return united + Text(version->last_gap);
        return std::nullopt;
    }

    // A rung's logic comes after its comment.
    static View last_data(View text) {
        const size_t start = text.rfind(OPEN), end = text.rfind(CLOSE);
        return start == View::npos || end < start ? "" : text.substr(start + OPEN.size(), end - start - OPEN.size());
    }

    // Rungs and lines of PLC code that name the same tags belong together, however far apart they are.
    static bool shares_logic(const Children& base, const std::vector<Children>& sides) {
        auto is_logic = [](const Node* node) { return node->text.starts_with("<Rung") || node->text.starts_with("<Line "); };
        std::vector<std::set<Text>> touched;
        auto collect = [&](const Children& from, const Children& to, std::set<Text>& names) {
            for (auto& [name, node] : from.in_order) {
                auto other = to.by_name.find(name);
                if (is_logic(node) && (other == to.by_name.end() || other->second->text != node->text))
                    names.merge(operands(last_data(node->text)));
            }
        };
        for (const Children& side : sides) {
            std::set<Text> names;
            collect(base, side, names), collect(side, base, names);
            if (std::ranges::any_of(touched, [&](auto& other) { return share_operands(names, other); })) return true;
            touched.push_back(std::move(names));
        }
        return false;
    }

    bool is_json_;
};
}  // namespace

static Answer unite_trees_of(const Text& base, const Texts& sides, std::optional<Node> (*read)(View), bool& readable) {
    std::vector<Node> nodes;
    for (const Text& side : sides) {
        auto node = read(side);
        if (!node) return readable = false, std::nullopt;
        nodes.push_back(std::move(*node));
    }
    auto old = read(base);
    if (!old) return readable = false, std::nullopt;
    Nodes versions;
    for (const Node& node : nodes) versions.push_back(&node);
    return DocumentUniter(read == read_json).unite(*old, versions);
}

std::optional<Answer> unite_documents(const Text& base, const Texts& sides, const Text& path) {
    const Text& sample = base.empty() ? sides.front() : base;
    bool readable = true;
    switch (plc_file(sample, path)) {
        case PlcFile::OTHER: return Answer();
        case PlcFile::TWINCAT:
        case PlcFile::AUTOMATION_STUDIO: return unite_trees_of(base, sides, read_xml, readable);
        case PlcFile::ROCKWELL: {
            Texts unnumbered;
            for (const Text& side : sides) {
                unnumbered.push_back(without_numbers(side));
                if (with_numbers(unnumbered.back()) != side) return Answer();
            }
            auto united = unite_trees_of(without_numbers(base), unnumbered, read_xml, readable);
            return united ? Answer(with_numbers(*united)) : Answer();
        }
        default: break;
    }
    if (!path.ends_with(".json") && !path.ends_with("data.bin")) return std::nullopt;
    auto united = unite_trees_of(base, sides, read_json, readable);
    return readable ? std::optional(united) : std::nullopt;
}

}  // namespace jobs
