// Fast tests of the rules, without a sandbox. The acceptance folder tests the whole program.
#include <random>

#include "arguments.hpp"
#include "blocks.hpp"
#include "links.hpp"
#include "repository.hpp"
#include "testing.hpp"
#include "verdict.hpp"

using namespace jobs;

template <typename Result>
static Text problem_of(const std::function<Result()>& action) {
    try {
        action();
        return "";
    } catch (const Error& error) {
        return error.what();
    }
}

// Lines

static void edits_lead_from_one_text_to_the_other() {
    std::mt19937 random(1);
    auto random_text = [&] {
        Text text;
        for (int i = random() % 12; i > 0; --i) text += Text(1, "abc"[random() % 3]) + "\n";
        return text;
    };
    for (int round = 0; round < 20000; ++round) {
        Text before = random_text(), after = random_text(), rebuilt;
        Lines old_lines = split_lines(before), new_lines = split_lines(after);
        size_t position = 0;
        for (const Edit& edit : edits_between(old_lines, new_lines)) {
            EXPECT(position == 0 || edit.start > position);
            while (position < edit.start) rebuilt += old_lines[position++];
            for (View line : edit.lines) rebuilt += line;
            position = edit.end;
        }
        while (position < old_lines.size()) rebuilt += old_lines[position++];
        EXPECT(rebuilt == after);
    }
}

// Blocks and uniting

struct Sample {
    Text path, base, place;  // new functions are added before `place`
    Text one, other;         // two functions
    Texts names;             // identifiers of everything in the base that can be called
};

static const Text PYTHON = R"("""Stock."""
import os

LIMIT = 4


def total(items):
    return sum(items)


class Stock:
    """Items held."""

    def add(self, item):
        self.item = item

    @property
    def size(self):
        return 1


if __name__ == "__main__":
    print(total([1]))
)";

static const std::vector<Sample> SAMPLES = {
    {"stock.py", PYTHON, "class Stock:", "def low():\n    return 1\n\n\n", "def high():\n    return 2\n\n\n", {"total", "Stock", "add", "size"}},
    {"stock.py", PYTHON, "\nif __name__", "    def low(self):\n        return 1\n\n", "    def high(self):\n        return 2\n\n", {"total", "Stock", "add", "size"}},
    {"stock.c", "#include <stdio.h>\n#define MAX(a, b) \\\n    ((a) > (b) ? (a) : (b))\n\nstatic int total(int a) {\n    return a; /* } */\n}\n\nint\nmain(void)\n{\n    char c = '{';\n    return total(1);\n}\n",
     "int\nmain", "int low(void) { return 1; }\n\n", "int high(void) {\n    return 2;\n}\n\n", {"total", "main"}},
    {"stock.hpp", "#pragma once\nnamespace shop {\n\nclass Stock {\npublic:\n    int size() const { return 1'000; }\n};\n\ninline const char* text = R\"(})\";\n\n}  // namespace shop\n",
     "};\n", "    int low() { return 1; }\n", "    int high() { return 2; }\n", {"shop", "Stock", "size"}},
    {"stock.ts", "import { sum } from './sum'\n\nexport const total = (items: number[]) => {\n  return `${sum(items)}`.replace(/[`{]/g, '')\n}\n\nexport class Stock {\n  size(): number {\n    return 1\n  }\n}\n",
     "export class", "export function low() {\n  return 1\n}\n\n", "export const high = () => 2\n\n", {"total", "Stock", "size"}},
    {"Page.tsx", "export function Page() {\n  return <p>It's {1}</p>\n}\n\nexport function Last() {\n  return null\n}\n",
     "export function Last", "export function Low() {\n  return <b />\n}\n\n", "export function High() {\n  return <i />\n}\n\n", {"Page", "Last"}},
    {"stock.go", "package stock\n\nimport \"fmt\"\n\nfunc (s *Stock) Size() int {\n\treturn 1\n}\n\nfunc main() {\n\tfmt.Println(1)\n}\n",
     "func main", "func low() int {\n\treturn 1\n}\n\n", "func high() int {\n\treturn 2\n}\n\n", {"Size", "main"}},
    {"stock.rs", "use std::fmt;\n\nimpl<'a> Stock<'a> {\n    pub fn size(&self) -> usize {\n        1\n    }\n}\n\nfn main() {\n    let c = '{';\n}\n",
     "fn main", "fn low() -> u8 { 1 }\n\n", "fn high() -> u8 {\n    2\n}\n\n", {"size", "main"}},
    {"Stock.java", "package shop;\n\npublic class Stock {\n    @Override\n    public String toString() {\n        return \"{\";\n    }\n\n    private int size;\n}\n",
     "    private int size;", "    int low() { return 1; }\n\n", "    int high() {\n        return 2;\n    }\n\n", {"Stock", "toString"}},
    {"Stock.cs", "using System;\n\nnamespace Shop {\n    public class Stock {\n        public int Size() {\n            return 1;\n        }\n    }\n}\n",
     "        public int Size", "        int Low() { return 1; }\n\n", "        int High() { return 2; }\n\n", {"Shop", "Stock", "Size"}},
    {"Stock.kt", "import shop.sum\n\nclass Stock {\n    fun size(): Int {\n        return 1\n    }\n}\n\nfun main() {\n    println(1)\n}\n",
     "fun main", "fun low(): Int {\n    return 1\n}\n\n", "fun high(): Int {\n    return 2\n}\n\n", {"Stock", "size", "main"}},
    {"Stock.swift", "import Foundation\n\nclass Stock {\n    func size() -> Int {\n        return 1\n    }\n}\n\nfunc last() {\n    print(1)\n}\n",
     "func last", "func low() -> Int {\n    return 1\n}\n\n", "func high() -> Int {\n    return 2\n}\n\n", {"Stock", "size", "last"}},
    {"stock.php", "<?php\nuse Shop\\Sum;\n\nclass Stock {\n    public function size() {\n        return 1; # one }\n    }\n}\n\nfunction last() {\n    return 1;\n}\n",
     "function last", "function low() {\n    return 1;\n}\n\n", "function high() {\n    return 2;\n}\n\n", {"Stock", "size", "last"}},
};

static void dividing_loses_nothing_and_finds_the_names() {
    for (const Sample& sample : SAMPLES) {
        auto blocks = divide(sample.base, sample.path);
        EXPECT(blocks);
        if (!blocks) { std::cerr << "  " << sample.path << "\n"; continue; }
        Text joined;
        Texts names;
        for (const Block& block : *blocks) {
            joined += block.text;
            if (!block.defines.empty()) names.push_back(block.defines);
        }
        EXPECT(joined == sample.base);
        EXPECT(names == sample.names);
        if (names != sample.names) std::cerr << "  " << sample.path << ": " << join(names, " ") << "\n";
    }
}

static void functions_added_in_one_place_are_both_kept() {
    for (const Sample& sample : SAMPLES) {
        Text one = replace(sample.base, sample.place, sample.one + sample.place), other = replace(sample.base, sample.place, sample.other + sample.place);
        auto united = unite(sample.base, {one, other}, sample.path);
        EXPECT(united && occurrences(*united, trim(sample.one)) == 1 && occurrences(*united, trim(sample.other)) == 1);
        EXPECT(united == unite(sample.base, {other, one}, sample.path));
        if (!united) std::cerr << "  " << sample.path << "\n";
    }
}

static void classes_added_in_one_place_are_both_kept() {
    const Text one = "class One:\n    size = 1\n", two = "class Two:\n    size = 2\n";
    EXPECT(unite("import os\n", {"import os\n" + one, "import os\n" + two}, "a.py") == "import os\n" + one + two);
}

static void three_sides_are_united_at_once() {
    Text one = replace(PYTHON, "sum(items)", "1"), two = replace(PYTHON, "LIMIT = 4", "LIMIT = 5"), three = replace(PYTHON, "        return 1", "        return 3");
    Text expected = replace(replace(replace(PYTHON, "sum(items)", "1"), "LIMIT = 4", "LIMIT = 5"), "        return 1", "        return 3");
    EXPECT(unite(PYTHON, {one, two, three}, "stock.py") == expected);
    EXPECT(unite(PYTHON, {three, one, two, one}, "stock.py") == expected);
}

static void real_disagreements_are_left_to_people() {
    auto refuses = [](const Text& base, const Text& one, const Text& other, const Text& path = "stock.py") {
        return !unite(base, {one, other}, path) && !unite(base, {other, one}, path);
    };
    const Text total = "return sum(items)", renamed = replace(PYTHON, "def total", "def plus"), print = "print(total([1]))";
    EXPECT(refuses(PYTHON, replace(PYTHON, total, "return 1"), replace(PYTHON, total, "return 2")));
    EXPECT(refuses(PYTHON, renamed, replace(PYTHON, "def total", "def add_up")));
    EXPECT(refuses(PYTHON, replace(PYTHON, "def total(items):\n    return sum(items)\n", ""), replace(PYTHON, total, "return 0")));
    EXPECT(refuses(PYTHON, replace(PYTHON, "LIMIT = 4", "LIMIT = 5"), replace(PYTHON, "LIMIT = 4", "LIMIT = 6")));
    // Two new functions with one name
    EXPECT(refuses(PYTHON, replace(PYTHON, "class Stock:", "def low():\n    return 1\n\n\nclass Stock:"),
                   replace(PYTHON, "class Stock:", "def low():\n    return 2\n\n\nclass Stock:")));
    // Statements run in order, so two edits that touch must not both be kept.
    EXPECT(refuses("a = 1\nb = 2\n", "a = 1\nc = 3\nb = 2\n", "a = 1\nd = 4\nb = 2\n"));
    EXPECT(refuses("a = 1\nb = 2\n", "a = 3\nb = 2\n", "a = 1\nc = 2\n"));
    EXPECT(unite_texts("a = 1\nb = 2\n", {"a = 3\nb = 2\n", "a = 1\nb = 4\n"}, "a.py")->same_lines);  // united, but worth a look
    // Within one line, two unchanged words must lie between the edits.
    EXPECT(unite("one two three four\n", {"1 two three four\n", "one two three 4\n"}, "notes.txt") == "1 two three 4\n");
    EXPECT(refuses("one two three four\n", "1 two three four\n", "one two 3 four\n", "notes.txt"));
    // Files that cannot be divided
    for (const Text& base : Texts{"def broken(:\n", "x = 1\r\n", "x = 'never ends\n", "def\n"}) EXPECT(refuses(base, base + "z = 1\n", base + "w = 1\n"));
    EXPECT(refuses("text\n", "text\none\n", "text\nother\n", "notes.txt"));
    EXPECT(refuses("int a(void) {\n", "int a(void) {\nint b;\n", "int a(void) {\nint c;\n", "broken.c"));
}

// Random files and random edits: every order agrees, and the result holds exactly the edits of each side.
static void order_never_matters_and_every_edit_survives() {
    using Functions = std::map<Text, Text>;
    std::mt19937 random(1);
    auto text_of = [](const Functions& functions) {
        Text text = "# start\n";
        for (auto& [name, body] : functions) text += body;
        return text;
    };
    auto function = [](const Text& name, int value) { return "def " + name + "():\n    return " + std::to_string(value) + "\n"; };
    int united_count = 0;
    for (int round = 0; round < 3000; ++round) {
        Functions base, expected;
        for (const char* name : {"b", "d", "f", "h", "j"}) base[name] = function(name, 0);
        expected = base;
        bool may_unite = true;
        std::map<Text, std::set<Text>> edits;  // "" means removed
        Texts sides;
        for (int side = 1; side <= 3; ++side) {
            Functions mine = base;
            for (auto& [name, body] : base) {
                int action = random() % 6;
                if (action == 0) edits[name].insert(mine[name] = function(name, side));
                if (action == 1) mine.erase(name), edits[name].insert("");
            }
            if (random() % 2) {
                Text name(1, "acegik"[random() % 6]);
                edits[name].insert(mine[name] = function(name, side));
            }
            sides.push_back(text_of(mine));
        }
        for (auto& [name, versions] : edits) {
            may_unite = may_unite && versions.size() == 1;
            if (versions.begin()->empty()) expected.erase(name);
            else expected[name] = *versions.begin();
        }
        auto united = unite(text_of(base), sides, "functions.py");
        while (std::ranges::next_permutation(sides).found) EXPECT(unite(text_of(base), sides, "functions.py") == united);
        EXPECT(united.has_value() <= may_unite);
        if (!united) continue;
        ++united_count;
        Functions found;
        auto blocks = divide(*united, "functions.py");
        for (const Block& block : *blocks)
            if (block.movable) found[block.defines] = Text(block.text.substr(block.text.find("def ")));
        EXPECT(found == expected);
    }
    EXPECT(united_count > 300);
}

// Whole projects

using Files = std::map<Text, Text>;  // "link:" and "run:" in front of the content give the kind of file

struct Project {
    TemporaryFolder temporary;
    Repository git{temporary.path / "store", temporary.path};

    Text tree(const Files& files) {
        Placements placed;
        for (auto& [path, content] : files) {
            bool link = content.starts_with("link:"), program = content.starts_with("run:");
            placed[path] = Entry{link ? "120000" : program ? "100755" : "100644", git.objects.write("blob", content)};
        }
        Texts refused;
        return git.objects.place("4b825dc642cb6eb9a060e54bf8d69288fbee4904", placed, refused);
    }
    Files files(const Text& tree) {
        Files found;
        for (auto& [path, change] : git.objects.difference("4b825dc642cb6eb9a060e54bf8d69288fbee4904", tree))
            found[path] = git.objects.read(change.after->id);
        return found;
    }
};

static const Text LONG = "one\ntwo\nthree\nfour\nfive\nsix\n";

static void trees_are_united_in_any_order() {
    Project project;
    const Files base = {{"a.txt", LONG}, {"dir/b.txt", "b\n"}, {"c.bin", Text("\0\1", 2)}, {"tool", "go\n"}, {"link", "link:a"}};
    struct Case {
        const char* what;
        std::vector<std::function<void(Files&)>> sides;
        Texts conflicts;
        std::function<void(Files&)> expected;
    };
    auto set = [](Text path, Text content) { return [=](Files& files) { files[path] = content; }; };
    auto remove = [](Text path) { return [=](Files& files) { files.erase(path); }; };
    auto rename = [](Text from, Text to) { return [=](Files& files) { files[to] = files[from], files.erase(from); }; };
    auto nothing = [](Files&) {};
    const std::vector<Case> cases = {
        {"edits at both ends", {set("a.txt", replace(LONG, "one", "1")), set("a.txt", replace(LONG, "six", "6"))}, {},
         set("a.txt", replace(replace(LONG, "one", "1"), "six", "6"))},
        {"a renamed and an edited file", {rename("a.txt", "new/a.txt"), set("a.txt", replace(LONG, "one", "1"))}, {},
         [](Files& files) { files.erase("a.txt"), files["new/a.txt"] = replace(LONG, "one", "1"); }},
        {"two new names for one file", {rename("a.txt", "x.txt"), rename("a.txt", "y.txt")}, {"a.txt"}, nothing},
        {"two files with one new name", {rename("a.txt", "x.txt"), set("x.txt", "other\n")}, {"x.txt"}, nothing},
        {"removed by both", {remove("a.txt"), remove("a.txt")}, {}, remove("a.txt")},
        {"removed and edited", {remove("a.txt"), set("a.txt", replace(LONG, "one", "1"))}, {"a.txt"}, nothing},
        {"a file and a folder with one name", {set("x", "file\n"), set("x/y", "inside\n")}, {"x/y"}, nothing},
        {"a file that becomes a folder", {[](Files& files) { files.erase("tool"), files["tool/new"] = "x\n"; }, set("z", "z\n")}, {},
         [](Files& files) { files.erase("tool"), files["tool/new"] = "x\n", files["z"] = "z\n"; }},
        {"two edits of a binary file", {set("c.bin", Text("\0\2", 2)), set("c.bin", Text("\0\3", 2))}, {"c.bin"}, nothing},
        {"two new targets of a link", {set("link", "link:b"), set("link", "link:c")}, {"link"}, nothing},
        {"three sides", {set("x", "x\n"), remove("dir/b.txt"), set("a.txt", "new\n")}, {},
         [](Files& files) { files["x"] = "x\n", files.erase("dir/b.txt"), files["a.txt"] = "new\n"; }},
    };
    for (const Case& it : cases) {
        Texts sides;
        for (auto& edit : it.sides) {
            Files side = base;
            edit(side);
            sides.push_back(project.tree(side));
        }
        Merge merge = unite_trees(project.git.objects, project.tree(base), sides);
        std::ranges::reverse(sides);
        Merge reversed = unite_trees(project.git.objects, project.tree(base), sides);
        EXPECT(merge.conflicts == reversed.conflicts && merge.tree == reversed.tree);
        EXPECT(merge.conflicts == it.conflicts);
        if (merge.conflicts != it.conflicts) std::cerr << "  " << it.what << ": " << join(merge.conflicts, " ") << "\n";
        if (!it.conflicts.empty()) continue;
        Files expected = base;
        it.expected(expected);
        EXPECT(project.files(merge.tree) == expected);
    }
}

static void conflicts_show_both_versions_to_people() {
    Project project;
    Text base = project.tree({{"a.txt", LONG}, {"b.txt", LONG}});
    Text one = project.tree({{"a.txt", replace(LONG, "two", "2")}, {"b.txt", replace(LONG, "one", "1")}});
    Text other = project.tree({{"a.txt", replace(LONG, "two", "zwei")}});
    Merge merge = unite_trees(project.git.objects, base, {one, other}, {"ours", "theirs"});
    EXPECT(merge.conflicts == Texts({"a.txt", "b.txt"}));
    EXPECT(project.files(merge.tree)["a.txt"] == replace(LONG, "two\n", "<<<<<<< ours\n2\n=======\nzwei\n>>>>>>> theirs\n"));
    EXPECT(project.files(merge.tree)["b.txt"] == replace(LONG, "one", "1"));  // edited by one side, removed by the other

    // Git sees no clash between two settings with one name, so the file has to say it.
    const Text json = "{\n  \"a\": 1,\n  \"b\": 2,\n  \"c\": 3,\n  \"d\": 4\n}\n";
    merge = unite_trees(project.git.objects, project.tree({{"s.json", json}}),
                        {project.tree({{"s.json", replace(json, "{\n", "{\n  \"new\": 1,\n")}}),
                         project.tree({{"s.json", replace(json, "  \"d\"", "  \"new\": 2,\n  \"d\"")}})}, {"ours", "theirs"});
    EXPECT(merge.conflicts == Texts{"s.json"} && project.files(merge.tree)["s.json"].starts_with("<<<<<<< ours\nBoth versions"));
}

static void history_with_several_common_starts_is_followed() {
    Project project;
    auto commit = [&](const Files& files, const Texts& parents) { return project.git.commit(project.tree(files), parents, "x", {}); };
    const Text one = replace(LONG, "one", "1"), six = replace(LONG, "six", "6"), both = replace(one, "six", "6");
    Text start = commit({{"a", LONG}}, {}), left = commit({{"a", one}}, {start}), right = commit({{"a", six}}, {start});
    Text left_again = commit({{"a", replace(both, "two", "2")}}, {left, right}), right_again = commit({{"a", replace(both, "four", "4")}}, {right, left});
    EXPECT(project.git.merge_bases(left_again, right_again).size() == 2);
    Merge merge = project.git.merge(left_again, right_again);
    EXPECT(merge.conflicts.empty());
    EXPECT(project.files(merge.tree)["a"] == replace(replace(both, "two", "2"), "four", "4"));
    Text unrelated = commit({{"a", "z"}}, {});
    EXPECT(problem_of<Texts>([&] { return project.git.merge_bases(start, unrelated); }).contains("nothing") ||
           problem_of<Texts>([&] { return project.git.merge_bases(start, unrelated); }).contains("no history in common"));
}

// Links

static void links_are_found_in_every_language() {
    struct Case {
        Text path, base, removed, reshaped, body_only, user_path, user;
    };
    const std::vector<Case> cases = {
        {"stock.py", "def total(items):\n    return sum(items)\n", "def plus(items):\n    return sum(items)\n",
         "def total(items, tax):\n    return sum(items)\n", "def total(items):\n    return 1\n", "report.py",
         "from stock import total as t\n\nprint(t([1]))\n"},
        {"stock.c", "int total(int a) {\n    return a;\n}\n", "int plus(int a) {\n    return a;\n}\n", "int total(int a, int b) {\n    return a;\n}\n",
         "int total(int a) {\n    return 1;\n}\n", "main.c", "int main(void) {\n    return total(1);\n}\n"},
        {"stock.ts", "export function total(a) {\n  return a\n}\n", "export function plus(a) {\n  return a\n}\n",
         "export function total(a, b) {\n  return a\n}\n", "export function total(a) {\n  return 1\n}\n", "page.tsx",
         "import { total } from './stock'\n\nexport const Page = () => <p>{total(1)}</p>\n"},
    };
    for (const Case& it : cases) {
        Project project;
        Repository& git = project.git;
        Text base = project.tree({{it.path, it.base}}), user = project.tree({{it.path, it.base}, {it.user_path, it.user}});
        Footprint uses = footprint(git.objects, base, user);
        auto found = [&](const Files& edited) {
            Text side = project.tree(edited);
            return links(git, unite_trees(git.objects, base, {side, user}).tree, uses, footprint(git.objects, base, side), "b");
        };
        EXPECT(found({{it.path, it.removed}}) == Texts{"uses total, which b removes"});
        EXPECT(found({{it.path, it.reshaped}}) == Texts{"uses total, which b changes the parameters of"});
        EXPECT(found({{it.path, it.body_only}}).empty());
        EXPECT(found({{"moved_" + it.path, it.base}}).empty());
        EXPECT(relies_on(uses, footprint(git.objects, project.tree({{it.path, it.removed}}), base)));
        EXPECT(!relies_on(uses, footprint(git.objects, base, project.tree({{it.path, it.body_only}}))));
    }
}

static void names_with_another_definition_are_no_links() {
    Project project;
    Repository& git = project.git;
    const Text total = "def total():\n    return 1\n", use = "print(total())\n";
    auto found = [&](const Files& base, const Files& removed, const Files& user) {
        Text start = project.tree(base), one = project.tree(removed), other = project.tree(user);
        return links(git, unite_trees(git.objects, start, {one, other}).tree, footprint(git.objects, start, other), footprint(git.objects, start, one), "b");
    };
    EXPECT(found({{"a.py", total}}, {}, {{"a.py", total}, {"use.py", use}}).size() == 1);
    EXPECT(found({{"a.py", total}}, {}, {{"a.py", total}, {"use.py", total + use}}).empty());  // the user brings its own
    EXPECT(found({{"a.py", total}}, {{"a.py", replace(total, "()", "(tax)")}}, {{"a.py", total}, {"use.py", total + use}}).empty());
    EXPECT(found({{"a.py", total}, {"b.py", total}}, {{"b.py", total}}, {{"a.py", total}, {"b.py", total}, {"use.py", use}}).empty());
}

static void links_follow_names_that_nobody_defines() {
    Project project;
    Repository& git = project.git;
    auto found = [&](const Files& base, const Files& removed, const Files& user) {
        Text start = project.tree(base), one = project.tree(removed), other = project.tree(user);
        return links(git, unite_trees(git.objects, start, {one, other}).tree, footprint(git.objects, start, other), footprint(git.objects, start, one), "b");
    };
    const Text group = "struct Group {\n    int readerGroup;\n    int id;\n};\n", use = "void close(struct Group* g) {\n    g->readerGroup = 0;\n}\n";
    const Text smaller = replace(group, "    int readerGroup;\n", "");
    EXPECT(found({{"a.h", group}}, {{"a.h", smaller}}, {{"a.h", group}, {"b.c", use}}) == Texts{"uses readerGroup, which b removes"});
    EXPECT(found({{"a.h", group}, {"c.h", group}}, {{"a.h", smaller}, {"c.h", group}}, {{"a.h", group}, {"c.h", group}, {"b.c", use}}).empty());
    const Text comment = "// closes potentially\nint id;\n";
    EXPECT(found({{"a.h", comment}}, {{"a.h", "int id;\n"}}, {{"a.h", comment}, {"b.c", "// potentially\n"}}).empty());

    const Text calls = "void run(void) {\n    LOG_INFO(1);\n}\n", more = replace(calls, "(1)", "(1, 2)"), late = "void stop(void) {\n    LOG_INFO(3);\n}\n";
    EXPECT(found({{"a.c", calls}}, {{"a.c", more}}, {{"a.c", calls}, {"b.c", late}}) == Texts{"uses LOG_INFO, which b changes the parameters of"});
    EXPECT(found({{"a.c", calls}, {"c.c", calls}}, {{"a.c", more}, {"c.c", calls}}, {{"a.c", calls}, {"c.c", calls}, {"b.c", late}}).empty());

    const Text program = "int main(void) {\n    return 1;\n}\n", suite = "START_TEST(one) {\n    run();\n}\n";
    EXPECT(found({{"a.c", program}, {"b.c", replace(program, "int main", "long main")}}, {{"a.c", replace(program, "void", "int count")}, {"b.c", replace(program, "int main", "long main")}}, {{"a.c", program}, {"b.c", replace(program, "1", "2")}}).empty());
    EXPECT(found({{"a.c", suite}, {"b.c", suite}}, {{"a.c", replace(suite, "one", "two")}, {"b.c", suite}}, {{"a.c", suite}, {"b.c", suite + replace(suite, "one", "three")}}).empty());
    const Text view = "{\n  \"children\": []\n}", user = "{\n  \"script\": \"open(\\u0027Help/Main\\u0027)\"\n}";
    EXPECT(found({{"p/views/Help/Main/view.json", view}}, {}, {{"p/views/Help/Main/view.json", view}, {"p/views/Home/view.json", user}}) ==
           Texts{"uses Help/Main, which b removes"});
}

// Verdicts, policies and arguments

static void only_clean_complete_reports_pass() {
    const Execution clean{"success", 0}, failed{"exit-code", 1};
    const Text passed = "<testcase classname='a.T' name='one'/>", skipped = "<testcase classname='a.T' name='two'><skipped/></testcase>";
    const Text broken = "<testcase classname='a.T' name='three'><failure/></testcase>", error = "<testcase classname='a.T' name='four'><error/></testcase>";
    struct Case {
        Text expected, cases;
        Execution execution;
        bool allow_skips = false;
        Texts required = {};
    };
    const std::vector<Case> expectations = {
        {"pass", passed, clean}, {"pass", passed, clean, false, {"a.T.one"}}, {"pass", passed + skipped, clean, true},
        {"fail", passed + broken, failed}, {"fail", passed + error, failed}, {"fail", passed + broken, clean},
        {"inconclusive", "", clean}, {"inconclusive", "<unfinished", clean}, {"inconclusive", passed, failed},
        {"inconclusive", passed, {"timeout", 1}}, {"inconclusive", passed, {"oom-kill", 0}}, {"inconclusive", passed + skipped, clean},
        {"inconclusive", skipped, clean, true}, {"inconclusive", passed, clean, false, {"a.T.gone"}},
        {"inconclusive", passed + skipped, clean, true, {"a.T.two"}},
    };
    for (const Case& it : expectations) {
        Check check{.name = "unit", .allow_skips = it.allow_skips, .required_tests = it.required};
        Verdict verdict = judge(check, it.execution, "<testsuite>" + it.cases + "</testsuite>");
        EXPECT(verdict.outcome == it.expected);
    }
    EXPECT(judge({}, clean, "").outcome == "inconclusive");
}

static void mistakes_in_a_policy_are_refused() {
    TemporaryFolder temporary;
    const fs::path path = temporary.path / "policy.toml";
    const Text valid = "[[checks]]\nname = \"unit\"  # comment\ncommand = [\n  \"sh\", '-c',\n  \"say \\\"hi\\\"\",\n]\n";
    auto load = [&](const Text& text) {
        write_file(path, text);
        return load_policy(path);
    };
    EXPECT(load(valid + "timeout_seconds = 9\nallow_skips = true\n").checks[0].command == Texts({"sh", "-c", "say \"hi\""}));
    EXPECT(load(valid + "timeout_seconds = 9\n").checks[0].timeout_seconds == 9);
    const Text command = "command = [\n  \"sh\", '-c',\n  \"say \\\"hi\\\"\",\n]";
    for (const Text& text : Texts{valid + "required_test = [\"misspelled\"]", valid + "required_tests = \"no list\"", valid + "allow_skips = \"no\"",
                                  valid + "timeout_seconds = 0", valid + "timeout_seconds = 1.5", valid + "memory_mb = true", valid + valid,
                                  valid + "name = \"twice\"", replace(valid, "\"unit\"", "\"../escape\""), replace(valid, command, "command = \"sh\""),
                                  replace(valid, command, "command = []"), replace(valid, command, "command = [1]"), "trusted_dir = \"missing\"\n" + valid,
                                  "read_only = [\"relative\"]\n" + valid, "unknown = 1\n" + valid, "[other]\n" + valid, Text("not a policy")})
        EXPECT(!problem_of<Policy>([&] { return load(text); }).empty());

    const Text with_trusted = "trusted_dir = \"trusted\"\n" + valid;
    fs::create_directory(temporary.path / "trusted");
    write_file(temporary.path / "trusted/test_a.py", "one");
    const Text first = load(with_trusted).digest;
    EXPECT(load(with_trusted).digest == first);
    write_file(temporary.path / "trusted/test_a.py", "two");
    EXPECT(load(with_trusted).digest != first);
}

static void arguments_are_understood_or_refused() {
    const Texts values = {"PROJECT", "[COMMIT]"};
    const std::vector<Option> options = {{"--target", "BRANCH", "main"}, {"--json"}, {"--policy", "FILE", "", true}};
    Arguments arguments({"shop", "--policy=p", "--target", "next", "--json"}, values, options);
    EXPECT(arguments["PROJECT"] == "shop" && arguments["--policy"] == "p" && arguments["--target"] == "next");
    EXPECT(arguments.has("--json") && !arguments.has("[COMMIT]"));
    EXPECT(Arguments({"shop", "--policy", "p"}, values, options)["--target"] == "main");
    for (const Texts& words : std::vector<Texts>{{}, {"shop"}, {"shop", "--policy"}, {"shop", "a", "b", "--policy", "p"},
                                                 {"shop", "--policy", "p", "--unknown"}, {"shop", "--policy", "p", "--json=1"}})
        EXPECT(!problem_of<Arguments>([&] { return Arguments(words, values, options); }).empty());
}

int main() {
    const std::map<Text, void (*)()> tests = {
        {"edits lead from one text to the other", edits_lead_from_one_text_to_the_other},
        {"dividing loses nothing and finds the names", dividing_loses_nothing_and_finds_the_names},
        {"functions added in one place are both kept", functions_added_in_one_place_are_both_kept},
        {"classes added in one place are both kept", classes_added_in_one_place_are_both_kept},
        {"three sides are united at once", three_sides_are_united_at_once},
        {"real disagreements are left to people", real_disagreements_are_left_to_people},
        {"order never matters and every edit survives", order_never_matters_and_every_edit_survives},
        {"trees are united in any order", trees_are_united_in_any_order},
        {"conflicts show both versions to people", conflicts_show_both_versions_to_people},
        {"history with several common starts is followed", history_with_several_common_starts_is_followed},
        {"links are found in every language", links_are_found_in_every_language},
        {"names with another definition are no links", names_with_another_definition_are_no_links},
        {"links follow names that nobody defines", links_follow_names_that_nobody_defines},
        {"only clean complete reports pass", only_clean_complete_reports_pass},
        {"mistakes in a policy are refused", mistakes_in_a_policy_are_refused},
        {"arguments are understood or refused", arguments_are_understood_or_refused},
    };
    return run_tests(tests);
}
