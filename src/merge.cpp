#include "merge.hpp"

#include <algorithm>
#include <set>

#include "lines.hpp"
#include "plc.hpp"
#include "unite.hpp"

namespace jobs {

static const Text LINK = "120000", SUBMODULE = "160000";
static constexpr size_t MOST_PAIRS = 10000;  // comparing more files than this to find renamed ones is not worth the time

namespace {

// One file as a side left it: where it is now and what it holds.
struct Version {
    Text path;
    Entry entry;
    auto operator<=>(const Version&) const = default;
};
using Versions = std::set<std::optional<Version>>;  // nothing means that a side removed the file

struct Original {
    Text path;
    std::optional<Entry> entry;  // nothing if the sides created the file
    auto operator<=>(const Original&) const = default;
};
}  // namespace

// How much two texts have in common, from 0 to 1.
static double similarity(const Text& one, const Text& other) {
    std::multiset<View> lines;
    for (View line : split_lines(one)) lines.insert(line);
    size_t common = 0;
    for (View line : split_lines(other))
        if (auto found = lines.find(line); found != lines.end()) common += line.size(), lines.erase(found);
    return static_cast<double>(common) / static_cast<double>(std::max({one.size(), other.size(), size_t{1}}));
}

// A removed file and a new one that are at least half the same are one renamed file. Returns {old path: new path}.
static std::map<Text, Text> renamed_files(Objects& objects, const Changed& changed) {
    std::vector<std::pair<Text, Entry>> removed, added;
    for (auto& [path, change] : changed) {
        if (!change.after && change.before->mode != SUBMODULE) removed.emplace_back(path, *change.before);
        if (!change.before && change.after->mode != SUBMODULE) added.emplace_back(path, *change.after);
    }
    std::map<Text, Text> renamed, contents;
    if (removed.size() * added.size() > MOST_PAIRS) return renamed;
    auto content = [&](const Text& id) -> const Text& {
        auto [known, is_new] = contents.try_emplace(id);
        if (is_new) known->second = objects.read(id);
        return known->second;
    };
    std::vector<std::tuple<double, Text, Text>> pairs;
    for (auto& [old_path, before] : removed)
        for (auto& [new_path, after] : added) {
            double score = before.id == after.id ? 2 : similarity(content(before.id), content(after.id));
            if (score >= 0.5) pairs.emplace_back(-score, old_path, new_path);
        }
    std::ranges::sort(pairs);
    std::set<Text> taken;
    for (auto& [score, old_path, new_path] : pairs)
        if (!renamed.contains(old_path) && taken.insert(new_path).second) renamed[old_path] = new_path;
    return renamed;
}

static void collect(Objects& objects, const Changed& changed, std::map<Original, Versions>& files) {
    auto renamed = renamed_files(objects, changed);
    std::set<Text> arrived;
    for (auto& [old_path, new_path] : renamed) arrived.insert(new_path);
    for (auto& [path, change] : changed) {
        if (auto found = renamed.find(path); found != renamed.end())
            files[{path, change.before}].insert(Version{found->second, *changed.at(found->second).after});
        else if (!change.after) files[{path, change.before}].insert(std::nullopt);
        else if (!arrived.contains(path)) files[{path, change.before}].insert(Version{path, *change.after});
    }
}

// The one value that sides changed something to, or the old value. Nothing if they disagree.
static std::optional<Text> agree(const Text& before, const std::set<Text>& values) {
    std::set<Text> changed = values;
    changed.erase(before);
    if (changed.size() > 1) return std::nullopt;
    return changed.empty() ? before : *changed.begin();
}

namespace {
class FileUniter {
public:
    FileUniter(Objects& objects, const Original& original, const Versions& versions) : objects_(objects), original_(original) {
        std::set<Text> paths, modes;
        for (auto& version : versions) {
            if (!version) continue;
            paths.insert(version->path), modes.insert(version->entry.mode), ids_.insert(version->entry.id);
        }
        removed_ = versions.contains(std::nullopt);
        path_ = agree(original.path, paths);
        mode_ = agree(original.entry ? original.entry->mode : "", modes);
    }

    // The united file, or nothing if the sides disagree.
    std::optional<Version> unite() {
        if (removed_ || !path_ || !mode_) return std::nullopt;
        Text before = original_.entry ? original_.entry->id : "";
        if (auto id = agree(before, ids_)) return Version{*path_, {*mode_, *id}};
        if (*mode_ == LINK || *mode_ == SUBMODULE) return std::nullopt;
        Text base = original_.entry ? objects_.read(before) : "";
        Texts sides;
        for (const Text& id : ids_) sides.push_back(objects_.read(id));
        if (base.contains('\0') || std::ranges::any_of(sides, [](const Text& side) { return side.contains('\0'); })) {
            if (!path_->ends_with("/thumbnail.png")) return std::nullopt;
            return Version{*path_, {*mode_, *ids_.rbegin()}};  // Ignition draws a new one when somebody saves the view
        }
        auto united = unite_texts(base, sides, *path_);
        if (!united) return std::nullopt;
        same_lines = united->same_lines;
        return Version{*path_, {*mode_, objects_.write("blob", united->text)}};
    }

    bool same_lines = false;

private:
    Objects& objects_;
    const Original& original_;
    std::set<Text> ids_;
    std::optional<Text> path_, mode_;
    bool removed_;
};
}  // namespace

// Let Git mark where two versions of a file disagree. If one side removed the file, keep what the other made of it.
static std::optional<Entry> marked(Objects& objects, const Original& original, const Changed& one, const Changed& other, const Texts& names) {
    auto now = [&](const Changed& changed) {
        auto found = changed.find(original.path);
        return found == changed.end() ? original.entry : found->second.after;
    };
    auto mine = now(one), theirs = now(other);
    if (!mine || !theirs) return mine ? mine : theirs;
    if (mine->mode == LINK || theirs->mode == LINK || mine->mode == SUBMODULE || theirs->mode == SUBMODULE) return mine;
    TemporaryFolder temporary;
    const fs::path& folder = temporary.path;
    write_file(folder / "mine", objects.read(mine->id));
    write_file(folder / "base", original.entry ? objects.read(original.entry->id) : "");
    write_file(folder / "theirs", objects.read(theirs->id));
    Result result = run({"git", "merge-file", "-p", "-L", names[0], "-L", "base", "-L", names[1], (folder / "mine").string(),
                         (folder / "base").string(), (folder / "theirs").string()});
    // Git cannot see that two pieces of PLC logic belong together, so the file itself has to say it.
    if (result.exit_code == 0 || plc_file(result.out, original.path) != PlcFile::NONE)
        result.out = "<<<<<<< " + names[0] + "\nBoth versions changed things that belong together. Compare them, then remove these two lines.\n" + result.out;
    return result.exit_code < 128 ? Entry{mine->mode, objects.write("blob", result.out)} : *mine;
}

Merge unite_trees(Objects& objects, const Text& base, const Texts& sides, const Texts& names) {
    std::vector<Changed> changes;
    std::map<Original, Versions> files;
    for (const Text& side : std::set<Text>(sides.begin(), sides.end())) {
        if (side == base) continue;
        changes.push_back(objects.difference(base, side));
        collect(objects, changes.back(), files);
    }
    if (changes.size() < 2) return {changes.empty() ? base : *std::ranges::find_if(sides, [&](auto& side) { return side != base; }), {}, {}};

    Merge merge;
    Placements placed;
    auto put = [&](const Text& path, const std::optional<Entry>& entry) {
        auto [old, is_new] = placed.try_emplace(path, entry);
        if (is_new || !old->second) old->second = entry;
        else if (entry && *entry != *old->second) merge.conflicts.push_back(path);  // two files want one name
    };
    for (auto& [original, versions] : files) {
        FileUniter uniter(objects, original, versions);
        auto version = versions.size() == 1 ? *versions.begin() : uniter.unite();
        if (uniter.same_lines) merge.same_lines.push_back(original.path);
        if (!version && versions.size() > 1) {
            merge.conflicts.push_back(original.path);
            if (!names.empty())
                put(original.path, marked(objects, original, objects.difference(base, sides[0]), objects.difference(base, sides[1]), names));
            continue;
        }
        if (original.entry && (!version || version->path != original.path)) put(original.path, std::nullopt);
        if (version) put(version->path, version->entry);
    }
    merge.tree = objects.place(base, placed, merge.conflicts);
    std::ranges::sort(merge.conflicts);
    merge.conflicts.erase(std::ranges::unique(merge.conflicts).begin(), merge.conflicts.end());
    return merge;
}

}  // namespace jobs
