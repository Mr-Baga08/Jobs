#include "objects.hpp"

#include <sys/stat.h>
#include <zlib.h>

#include <algorithm>

namespace jobs {

Texts git_environment() {
    const char* path = getenv("PATH");
    return {Text("PATH=") + (path ? path : "/usr/bin:/bin"), "LC_ALL=C", "GIT_CONFIG_GLOBAL=/dev/null", "GIT_CONFIG_NOSYSTEM=1",
            "GIT_ALLOW_PROTOCOL=file", "GIT_NO_REPLACE_OBJECTS=1"};
}

Result run_git(const fs::path& folder, const Texts& arguments, const std::vector<int>& accepted, View input,
               const Texts& extra_environment) {
    Texts command = {"git", "-C", folder.string()}, environment = git_environment();
    command.insert(command.end(), arguments.begin(), arguments.end());
    environment.insert(environment.end(), extra_environment.begin(), extra_environment.end());
    Result result = run(command, input, environment);
    if (std::ranges::find(accepted, result.exit_code) == accepted.end())
        throw Error("git " + arguments[0] + " failed: " + trim(result.err));
    return result;
}

static const Text EMPTY_TREE = "4b825dc642cb6eb9a060e54bf8d69288fbee4904";

Text Objects::read(const Text& id) {
    if (id == EMPTY_TREE) return "";
    if (!reader_) reader_ = std::make_unique<Helper>(Texts{"git", "-C", repository_.string(), "cat-file", "--batch"}, git_environment());
    reader_->send(id + "\n");
    Texts header = split(reader_->read_line(), ' ');  // ID, kind, size
    if (header.size() != 3) throw Error("object " + id + " is missing from the store");
    Text content = reader_->read(std::stoul(header[2]));
    reader_->read(1);
    return content;
}

Text Objects::write(View kind, View content) {
    Text object = Text(kind) + " " + std::to_string(content.size()) + '\0' + Text(content), id = to_hex(sha1(object));
    fs::path path = repository_ / "objects" / id.substr(0, 2) / id.substr(2);
    if (fs::exists(path)) return id;
    uLongf size = compressBound(object.size());
    Text packed(size, '\0');
    compress2(reinterpret_cast<Bytef*>(packed.data()), &size, reinterpret_cast<const Bytef*>(object.data()), object.size(), 1);
    fs::create_directories(path.parent_path());
    fs::path temporary = path.parent_path() / ("new-" + std::to_string(getpid()));
    write_file(temporary, View(packed).substr(0, size));
    chmod(temporary.c_str(), 0444);
    fs::rename(temporary, path);  // so that nobody ever sees half an object
    return id;
}

Text Objects::tree_of(const Text& commit) { return read(commit).substr(5, 40); }

bool Objects::is_parent(const Text& commit, const Text& child) {
    Text content = read(child);
    return content.substr(0, content.find("\n\n")).contains("\nparent " + commit);
}

const Objects::Folder& Objects::folder(const Text& id) {
    auto [known, is_new] = folders_.try_emplace(id);
    if (!is_new) return known->second;
    Text content = read(id);
    for (size_t at = 0; at < content.size();) {  // mode, space, name, zero byte, 20 bytes of ID
        size_t space = content.find(' ', at), zero = content.find('\0', space);
        known->second[content.substr(space + 1, zero - space - 1)] = {content.substr(at, space - at), to_hex(View(content).substr(zero + 1, 20))};
        at = zero + 21;
    }
    return known->second;
}

std::optional<Entry> Objects::find(const Text& tree, const Text& path) {
    Entry found{"40000", tree};
    for (const Text& name : split(path, '/')) {
        if (!found.is_folder()) return std::nullopt;
        auto inside = folder(found.id).find(name);
        if (inside == folder(found.id).end()) return std::nullopt;
        found = inside->second;
    }
    return found;
}

Changed Objects::difference(const Text& one_tree, const Text& other_tree) {
    Changed found;
    compare(one_tree, other_tree, "", found);
    return found;
}

void Objects::compare(const Text& one, const Text& other, const Text& prefix, Changed& found) {
    if (one == other) return;
    std::map<Text, Change> entries;
    for (auto& [name, entry] : folder(one)) entries[name].before = entry;
    for (auto& [name, entry] : folder(other)) entries[name].after = entry;
    for (auto& [name, change] : entries) {
        if (change.before == change.after) continue;
        Change files = change;
        Text folders[2] = {EMPTY_TREE, EMPTY_TREE};
        if (change.before && change.before->is_folder()) folders[0] = change.before->id, files.before.reset();
        if (change.after && change.after->is_folder()) folders[1] = change.after->id, files.after.reset();
        compare(folders[0], folders[1], prefix + name + "/", found);
        if (files.before || files.after) found[prefix + name] = files;
    }
}

Text Objects::place(const Text& tree, const Placements& files, Texts& refused) {
    Placements removals, additions;
    for (auto& [path, entry] : files) (entry ? additions : removals)[path] = entry;
    Text cleared = place_in(tree, removals, "", refused);  // first, so that a removed file makes room for a folder
    return place_in(cleared, additions, "", refused);
}

// `files` holds paths below this folder. `prefix` is the folder's own path, for reporting.
Text Objects::place_in(const Text& tree, const Placements& files, const Text& prefix, Texts& refused) {
    if (files.empty()) return tree;
    Folder entries = folder(tree);
    std::map<Text, Placements> below;
    for (auto& [path, entry] : files) {
        size_t slash = path.find('/');
        if (slash != Text::npos) {
            below[path.substr(0, slash)][path.substr(slash + 1)] = entry;
        } else if (!entry) {
            entries.erase(path);
        } else if (auto old = entries.find(path); old != entries.end() && old->second.is_folder()) {
            refused.push_back(prefix + path);
        } else {
            entries[path] = *entry;
        }
    }
    for (auto& [name, inside] : below) {
        auto old = entries.find(name);
        if (old != entries.end() && !old->second.is_folder()) {
            for (auto& [path, entry] : inside) refused.push_back(prefix + name + "/" + path);
            continue;
        }
        Text changed = place_in(old == entries.end() ? EMPTY_TREE : old->second.id, inside, prefix + name + "/", refused);
        if (changed == EMPTY_TREE) entries.erase(name);
        else entries[name] = {"40000", changed};
    }
    return write_folder(entries);
}

Text Objects::write_folder(const Folder& entries) {
    auto sort_key = [](const auto& entry) { return entry.second.is_folder() ? entry.first + "/" : entry.first; };  // Git's order
    std::vector<std::pair<Text, Entry>> sorted(entries.begin(), entries.end());
    std::ranges::sort(sorted, {}, sort_key);
    Text content;
    for (auto& [name, entry] : sorted) content += entry.mode + " " + name + '\0' + from_hex(entry.id);
    Text id = write("tree", content);
    folders_[id] = entries;
    return id;
}

}  // namespace jobs
