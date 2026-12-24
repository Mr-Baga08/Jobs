#include "unite.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <span>

#include "blocks.hpp"
#include "document.hpp"
#include "plc.hpp"

namespace jobs {

// How far apart two sides must stay within one line: nearer edits are often about the same thing.
static constexpr int WORDS_BETWEEN = 2;

static Text apply(const Lines& base, size_t start, size_t end, const std::vector<Edit>& edits) {
    Text result;
    for (const Edit& edit : edits) {
        for (; start < edit.start; ++start) result += base[start];
        for (View part : edit.lines) result += part;
        start = edit.end;
    }
    for (; start < end; ++start) result += base[start];
    return result;
}

namespace {
// Every edit of every side in order. An edit that two sides agree on is there once, and knows both.
struct Edits {
    Edits(const Lines& base, const std::set<View>& sides, Lines (*divide)(View)) {
        for (View side : sides) {
            for (Edit& edit : edits_between(base, kept.emplace_back(divide(side)))) owners[std::move(edit)].insert(kept.size());
        }
    }
    std::vector<Lines> kept;  // the edits point into these
    std::map<Edit, std::set<size_t>> owners;
};
}  // namespace

static bool share_an_owner(const std::set<size_t>& one, const std::set<size_t>& other) {
    return std::ranges::any_of(one, [&](size_t side) { return other.contains(side); });
}

// Unite edits inside the same lines, word by word.
static std::optional<Text> unite_words(View base, const std::set<View>& sides) {
    const Lines words = split_words(base);
    const Edits edits(words, sides, split_words);
    std::vector<Edit> all;
    const std::set<size_t>* previous = nullptr;
    for (auto& [edit, owners] : edits.owners) {
        if (previous && !share_an_owner(*previous, owners)) {
            if (edit.start < all.back().end) return std::nullopt;
            auto between = std::span(words).subspan(all.back().end, edit.start - all.back().end);
            if (std::ranges::count_if(between, [](View word) { return !trim(word).empty(); }) < WORDS_BETWEEN) return std::nullopt;
        } else if (previous && edit.start <= all.back().end) return std::nullopt;
        all.push_back(edit);
        previous = &owners;
    }
    return apply(words, 0, words.size(), all);
}

// Unite edits to different lines. Where edits touch, unite their words, or give up if that is not allowed.
static std::optional<Text> unite_lines(View base, const std::set<View>& sides, bool by_word) {
    const Lines lines = split_lines(base);
    const Edits edits(lines, sides, split_lines);
    Text united;
    size_t position = 0;
    for (auto next = edits.owners.begin(); next != edits.owners.end();) {
        const size_t start = next->first.start;
        size_t end = start;
        std::map<size_t, std::vector<Edit>> touching;  // by side
        size_t count = 0;
        for (; next != edits.owners.end() && (count == 0 || next->first.start <= end); ++next, ++count) {
            end = std::max(end, next->first.end);
            for (size_t side : next->second) touching[side].push_back(next->first);
        }
        united += apply(lines, position, start, {});
        position = end;
        if (count > 1 && !by_word) return std::nullopt;
        std::set<Text> versions;
        for (auto& [side, own] : touching) versions.insert(apply(lines, start, end, own));
        auto together = count == 1 ? *versions.begin() : unite_words(apply(lines, start, end, {}), {versions.begin(), versions.end()});
        if (!together) return std::nullopt;
        united += *together;
    }
    return united + apply(lines, position, lines.size(), {});
}

// Uniting block by block

using Index = std::map<View, const Block*>;

static Index index_of(const Blocks& blocks) {
    Index index;
    for (const Block& block : blocks) index[block.name] = &block;
    return index;
}

static const Block* find(const Index& index, View name) {
    auto found = index.find(name);
    return found == index.end() ? nullptr : found->second;
}

static bool same(const Block* one, const Block* other) { return one && other ? *one == *other : one == other; }

// Functions may be edited and moved about freely. Other statements run in order. Where a side changed those:
// an edited or removed one counts as 2 * its place, and a new one lies between its neighbours.
static std::map<size_t, Text> changed_statements(const Blocks& base, const Index& base_index, const Blocks& side, const Index& side_index) {
    std::map<size_t, Text> changed;
    std::map<View, size_t> places;
    for (const Block& block : base) {
        places[block.name] = 2 * places.size() + 2;
        const Block* now = find(side_index, block.name);
        if (!block.movable && !same(&block, now)) changed[places[block.name]] = now ? Text(now->text) : "";
    }
    size_t place = 0;
    for (const Block& block : side) {
        if (base_index.contains(block.name)) place = places[block.name];
        else if (!block.movable && (block.container.empty() || base_index.contains(block.container))) changed[place + 1] += block.text;
    }
    return changed;
}

// Whether two sides changed statements next to each other, where the order could matter. One statement that both changed
// is united like any other block.
static bool statements_touch(const std::map<size_t, Text>& one, const std::map<size_t, Text>& other) {
    return std::ranges::any_of(one, [&](auto& mine) {
        if (other.contains(mine.first) && other.at(mine.first) == mine.second) return false;
        return std::ranges::any_of(other, [&](auto& theirs) {
            if (one.contains(theirs.first) && one.at(theirs.first) == theirs.second) return false;
            const size_t apart = std::max(mine.first, theirs.first) - std::min(mine.first, theirs.first);
            return apart == 0 ? mine.first % 2 == 1 : apart <= 2;
        });
    });
}

// New text by its place in the base: 0 is before the first block. Nothing if the side also reordered old blocks.
static std::optional<std::map<size_t, Text>> additions(const Blocks& base, const Blocks& side) {
    std::map<View, size_t> places;
    for (const Block& block : base) places[block.name] = places.size() + 1;
    std::map<size_t, Text> added;
    size_t current = 0;
    for (const Block& block : side) {
        auto place = places.find(block.name);
        if (place == places.end()) added[current] += block.text;
        else if (place->second < current) return std::nullopt;
        else current = place->second;
    }
    return added;
}

// One block in all its versions. A side that removed it gives no version.
static std::optional<Text> unite_block(const Block& base, const std::vector<Index>& sides, bool by_word) {
    std::set<View> edited;
    bool removed = false;
    for (const Index& side : sides) {
        const Block* version = find(side, base.name);
        if (!version) removed = true;
        else if (!same(version, &base)) edited.insert(version->text);
    }
    if (removed) return edited.empty() ? std::optional<Text>("") : std::nullopt;
    if (edited.empty()) return Text(base.text);
    return edited.size() == 1 ? Text(*edited.begin()) : unite_lines(base.text, edited, by_word);
}

// Whether two sides put different new text in the place of one old block, such as a function that both renamed.
static bool replace_differently(const std::vector<Index>& sides, const std::set<Text>& added, const Block& next) {
    return added.size() > 1 && std::ranges::count_if(sides, [&](const Index& side) { return !side.contains(next.name); }) > 1;
}

// Every block that some side has and no side removed. Anything else means one name got two meanings.
static bool holds_exactly(const Text& united, const Text& path, const Index& base, const std::vector<Index>& sides) {
    auto blocks = divide(united, path);
    if (!blocks) return false;
    std::set<View> expected, found;
    for (const Index& side : sides)
        for (auto& [name, block] : side)
            if (!base.contains(name) || std::ranges::all_of(sides, [&](const Index& other) { return other.contains(name); }))
                expected.insert(name);
    for (const Block& block : *blocks) found.insert(block.name);
    return found == expected;
}

static std::optional<Text> unite_blocks(const Text& base_text, const std::set<View>& side_texts, const Text& path, bool by_word) {
    auto base = divide(base_text, path);
    if (!base) return std::nullopt;
    const Index base_index = index_of(*base);
    std::vector<Blocks> divided;
    for (View text : side_texts) {
        auto blocks = divide(text, path);
        if (!blocks) return std::nullopt;
        divided.push_back(std::move(*blocks));
    }
    std::vector<Index> sides;
    std::map<size_t, std::set<Text>> added;  // a set, so that additions at one place do not depend on who came first
    for (const Blocks& blocks : divided) {
        auto new_text = additions(*base, blocks);
        if (!new_text) return std::nullopt;
        for (auto& [place, text] : *new_text) added[place].insert(std::move(text));
        sides.push_back(index_of(blocks));
    }
    std::vector<std::map<size_t, Text>> statements;
    for (size_t i = 0; i < sides.size(); ++i) {
        statements.push_back(changed_statements(*base, base_index, divided[i], sides[i]));
        for (size_t other = 0; other < i; ++other)
            if (statements_touch(statements[i], statements[other])) return std::nullopt;
    }

    Text united = join({added[0].begin(), added[0].end()}, "");
    for (size_t place = 1; place <= base->size(); ++place) {
        auto block = unite_block((*base)[place - 1], sides, by_word);
        if (!block || replace_differently(sides, added[place - 1], (*base)[place - 1])) return std::nullopt;
        united += *block + join({added[place].begin(), added[place].end()}, "");
    }
    return holds_exactly(united, path, base_index, sides) ? std::optional(united) : std::nullopt;
}

// Windows writes \r\n, and some tools leave out the last line feed. Uniting is simpler without either.
namespace {
struct LineEnds {
    LineEnds(const Text& base, const Texts& sides) {
        auto all = [&](auto holds) { return holds(base) && std::ranges::all_of(sides, holds); };
        windows_ = all([](const Text& text) { return text.contains('\n') && join(split(without_returns(text), '\n'), "\r\n") == text; });
        unfinished_ = all([](const Text& text) { return !text.empty() && !text.ends_with('\n'); });
    }
    Text plain(Text text) const {
        if (windows_) text = without_returns(text);
        return unfinished_ ? text + "\n" : text;
    }
    Text restored(Text text) const {
        if (unfinished_ && text.ends_with('\n')) text.pop_back();
        return windows_ ? join(split(text, '\n'), "\r\n") : text;
    }

private:
    static Text without_returns(Text text) {
        std::erase(text, '\r');
        return text;
    }
    bool windows_, unfinished_;
};
}  // namespace

std::optional<United> unite_texts(const Text& base, const Texts& sides, const Text& path) {
    std::set<View> edited(sides.begin(), sides.end());
    edited.erase(base);
    if (edited.empty()) return United{base};
    if (edited.size() == 1) return United{Text(*edited.begin())};
    if (auto united = unite_documents(base, {edited.begin(), edited.end()}, path))
        return *united ? std::optional(United{**united}) : std::nullopt;

    const LineEnds ends(base, sides);
    const Text plain_base = ends.plain(base);
    Texts plain_sides;
    for (View side : edited) plain_sides.push_back(ends.plain(Text(side)));
    const std::set<View> plain(plain_sides.begin(), plain_sides.end());
    const PlcFile kind = plc_file(base, path);
    if (kind == PlcFile::STRUCTURED_TEXT && touch_the_same_logic(plain_base, {plain.begin(), plain.end()}, path)) return std::nullopt;
    for (bool by_word : {false, true}) {
        if (by_word && kind != PlcFile::NONE) break;
        auto united = unite_lines(plain_base, plain, by_word);
        if (!united) united = unite_blocks(plain_base, plain, path, by_word);
        if (united) return United{ends.restored(*united), by_word};
    }
    return std::nullopt;
}

}  // namespace jobs
