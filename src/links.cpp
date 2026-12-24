#include "links.hpp"

#include <algorithm>

#include "plc.hpp"
#include "tree.hpp"

namespace jobs {

static constexpr size_t SHORTEST_NAME = 3;  // shorter names, such as i or db, say too little

// In code, only words such as readerGroup or MAX_SIZE are surely names; others may come from comments. In the data of a
// plant every word may be one, such as a tag called Level.
static bool is_surely_a_name(const Text& word, bool is_plant_data) {
    if (std::isdigit(static_cast<unsigned char>(word[0]))) return false;
    auto turns = [](unsigned char before, unsigned char after) { return std::islower(before) && std::isupper(after); };
    return is_plant_data || word.contains('_') || std::ranges::adjacent_find(word, turns) != word.end();
}

static void add_words(View text, std::set<Text>& words) {
    for (size_t start = 0; start < text.size();) {
        if (!is_word(text[start])) { ++start; continue; }
        size_t end = start;
        while (end < text.size() && is_word(text[end])) ++end;
        if (end - start >= SHORTEST_NAME) words.emplace(text.substr(start, end - start));
        start = end;
    }
}

// The number of arguments in the brackets that open at `start`. Nothing if they never close.
static std::optional<size_t> count_arguments(View text, size_t start) {
    int depth = 0;
    size_t count = 0;
    bool is_empty = true;
    for (size_t i = start; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '"') {
            while (++i < text.size() && text[i] != '"') i += text[i] == '\\';
            is_empty = false;
        } else if (View("([{").contains(c)) ++depth;
        else if (View(")]}").contains(c) && --depth == 0) return is_empty ? 0 : count + 1;
        else if (c == ',' && depth == 1) ++count;
        else if (c == ';') return std::nullopt;
        if (i > start && !std::isspace(static_cast<unsigned char>(c))) is_empty = false;
    }
    return std::nullopt;
}

static void add_calls(View text, Calls& calls) {
    for (size_t at = 0; (at = text.find('(', at)) != View::npos; ++at) {
        size_t start = at;
        while (start > 0 && is_word(text[start - 1])) --start;
        if (at - start < SHORTEST_NAME) continue;
        if (auto count = count_arguments(text, at)) calls[Text(text.substr(start, at - start))].insert(*count);
    }
}

// Ignition refers to a view, named query or style by its folder.
static Text resource_name(const Text& path) {
    for (View kind : {"/views/", "/named-query/", "/style-classes/"}) {
        size_t start = path.find(kind), end = path.rfind('/');
        if (start != Text::npos && start + kind.size() < end) return path.substr(start + kind.size(), end - start - kind.size());
    }
    return "";
}

// Every quoted text in a line of JSON, also inside a script, whole and divided at blanks.
static void add_references(View line, std::set<Text>& words) {
    Text plain = unquote("\"" + Text(line) + "\"");
    std::ranges::replace_if(plain, [](char c) { return View("'{}").contains(c); }, '"');
    for (const Text& part : split(plain, '"')) {
        if (!part.contains('/')) continue;
        words.insert(part);
        for (const Text& word : split(part, ' ')) words.insert(word);
    }
}

// The text between the brackets after a name, with every blank taken as one space.
static Text parameters(View text, const Text& name) {
    size_t start = text.find(name + "(");
    if (start == View::npos) return "";
    Text found;
    int depth = 0;
    for (char c : text.substr(start + name.size())) {
        depth += c == '(';
        depth -= c == ')';
        if (std::isspace(static_cast<unsigned char>(c))) c = ' ';
        if (c != ' ' || !found.ends_with(' ')) found += c;
        if (depth == 0) break;
    }
    return found;
}

// START_TEST(adds_up) { ... } defines a test, not START_TEST.
static bool is_macro(const Text& name) {
    return std::ranges::none_of(name, [](unsigned char c) { return std::islower(c); });
}

using Definitions = std::map<Text, std::set<Text>>;  // name -> its parameters, wherever it is defined

// Returns whether the file could be read.
static bool add_definitions(const Text& text, const Text& path, Definitions& definitions) {
    auto blocks = divide(text, path);
    if (!blocks) return false;
    for (const Block& block : *blocks)
        if (block.defines.size() >= SHORTEST_NAME && !is_macro(block.defines)) definitions[block.defines].insert(parameters(block.text, block.defines));
    return true;
}

// Empty for a file that is not there, and for a submodule.
static Text content(Objects& objects, const std::optional<Entry>& entry) {
    return entry && entry->mode != "160000" ? objects.read(entry->id) : Text();
}

Footprint footprint(Objects& objects, const Text& base_tree, const Text& changed_tree) {
    Footprint found{.tree = changed_tree};
    Definitions before, after;
    for (auto& [path, change] : objects.difference(base_tree, changed_tree)) {
        Text old_text = content(objects, change.before), new_text = content(objects, change.after);
        if (old_text.contains('\0') || new_text.contains('\0')) continue;
        add_definitions(old_text, path, before);
        add_definitions(new_text, path, after);
        if (Text resource = resource_name(path); !resource.empty()) (change.after ? after : before)[resource];
        add_calls(old_text, found.calls_before), add_calls(new_text, found.calls_after);
        const bool is_plant_data = path.ends_with(".json") || plc_file(old_text, path) != PlcFile::NONE;
        std::set<Text> old_words;
        Lines old_lines = split_lines(old_text), new_lines = split_lines(new_text);
        for (const Edit& edit : edits_between(old_lines, new_lines)) {
            for (size_t i = edit.start; i < edit.end; ++i) add_words(old_lines[i], old_words);
            for (View line : edit.lines) {
                add_words(line, found.used);
                if (path.ends_with(".json")) add_references(line, found.used);
            }
        }
        for (const Text& word : old_words)
            if (is_surely_a_name(word, is_plant_data)) found.taken_out.insert(word);
    }
    found.used.erase("main");  // every program has its own
    for (auto& [name, shapes] : before) {
        auto now = after.find(name);
        if (now == after.end()) found.broken[name] = "removes";
        else if (now->second != shapes) found.broken[name] = "changes the parameters of";
    }
    for (auto& [name, shapes] : after) {
        if (!before.contains(name)) found.added.insert(name);
    }
    return found;
}

static Text search(Repository& git, const Text& tree, const std::set<Text>& words, const Texts& options) {
    if (words.empty()) return "";
    Texts arguments = {"grep", "-w", "-F", "-f", "-"};
    append(arguments, options);
    arguments.push_back(tree);
    return run_git(git.path(), arguments, {0, 1}, join({words.begin(), words.end()}, "\n") + "\n").out;
}

static Texts files_with(Repository& git, const Text& tree, const std::set<Text>& words) {
    Texts paths;
    for (const Text& found : split(search(git, tree, words, {"-l", "-z"}), '\0'))
        if (!found.empty()) paths.push_back(found.substr(found.find(':') + 1));
    return paths;
}

static Text content_of(Repository& git, const Text& tree, const Text& path) { return git.objects.read(tree + ":" + path); }

// The words that no file holds any more.
static std::set<Text> without_mention(Repository& git, const Text& tree, std::set<Text> words) {
    for (const Text& word : split(search(git, tree, words, {"-o", "-h"}), '\n')) words.erase(word);
    return words;
}

// Whether some file still defines the name, or might.
static bool is_defined(Repository& git, const Text& tree, const Text& name) {
    return std::ranges::any_of(files_with(git, tree, {name}), [&](const Text& path) {
        Definitions definitions;
        const bool readable = !language_of(path) || add_definitions(content_of(git, tree, path), path, definitions);
        return !readable || definitions.contains(name);
    });
}

// What `user` calls with a number of arguments that nobody uses any more since `breaker`.
static std::set<Text> called_the_old_way(Repository& git, const Footprint& user, const Footprint& breaker) {
    static const std::set<size_t> NEVER;
    auto counts = [](const Calls& calls, const Text& name) -> const std::set<size_t>& {
        auto found = calls.find(name);
        return found == calls.end() ? NEVER : found->second;
    };
    auto is_old = [&](const Text& name, const Calls& now) {
        return std::ranges::any_of(counts(user.calls_after, name), [&](size_t count) {
            return counts(breaker.calls_before, name).contains(count) && !counts(now, name).contains(count);
        });
    };
    std::set<Text> names;
    for (const Text& name : user.used)
        if (breaker.calls_after.contains(name) && is_old(name, breaker.calls_after)) names.insert(name);
    Calls everywhere;
    for (const Text& path : files_with(git, breaker.tree, names)) add_calls(content_of(git, breaker.tree, path), everywhere);
    std::erase_if(names, [&](const Text& name) { return !is_old(name, everywhere); });
    return names;
}

// What `breaker` did to the names that `user` newly uses: name -> action
static std::map<Text, Text> breaks(Repository& git, const Text& united, const Footprint& user, const Footprint& breaker) {
    std::map<Text, Text> found;
    std::set<Text> taken_out;
    for (const Text& name : user.used) {
        if (user.added.contains(name)) continue;
        auto known = breaker.broken.find(name);
        if (known != breaker.broken.end() && (known->second != "removes" || !is_defined(git, united, name))) found[name] = known->second;
        else if (breaker.taken_out.contains(name) && !breaker.used.contains(name)) taken_out.insert(name);
    }
    for (const Text& name : called_the_old_way(git, user, breaker))
        if (!user.added.contains(name)) found.emplace(name, "changes the parameters of");
    for (const Text& name : without_mention(git, breaker.tree, taken_out)) found[name] = "removes";
    return found;
}

Texts links(Repository& git, const Text& united, const Footprint& mine, const Footprint& theirs, const Text& other) {
    Texts found;
    for (auto& [name, action] : breaks(git, united, mine, theirs)) found.push_back("uses " + name + ", which " + other + " " + action);
    for (auto& [name, action] : breaks(git, united, theirs, mine)) found.push_back(action + " " + name + ", which " + other + " uses");
    return found;
}

bool changes_safety(Objects& objects, const Text& base_tree, const Text& changed_tree) {
    return std::ranges::any_of(objects.difference(base_tree, changed_tree), [&](const auto& file) {
        return changes_safety(content(objects, file.second.before), content(objects, file.second.after), file.first);
    });
}

bool relies_on(const Footprint& later, const Footprint& earlier) {
    return std::ranges::any_of(later.used, [&](const Text& word) { return earlier.added.contains(word) || earlier.broken.contains(word); });
}

}  // namespace jobs
