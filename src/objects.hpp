// Read and write Git's own objects without starting Git each time.
#pragma once
#include <map>
#include <memory>
#include <optional>

#include "process.hpp"

namespace jobs {

// No user or system Git settings, and no protocol except local files, so nothing can reach a network.
Texts git_environment();

Result run_git(const fs::path& folder, const Texts& arguments, const std::vector<int>& accepted = {0}, View input = {},
               const Texts& extra_environment = {});

// A file or folder as a Git tree lists it.
struct Entry {
    Text mode, id;
    bool is_folder() const { return mode == "40000"; }
    auto operator<=>(const Entry&) const = default;
};

struct Change {
    std::optional<Entry> before, after;
};
using Changed = std::map<Text, Change>;                 // by path
using Placements = std::map<Text, std::optional<Entry>>;  // by path; nothing means remove

class Objects {
public:
    explicit Objects(fs::path repository) : repository_(std::move(repository)) {}

    Text read(const Text& id);
    Text write(View kind, View content);  // returns the ID
    Text tree_of(const Text& commit);
    bool is_parent(const Text& commit, const Text& child);

    Changed difference(const Text& one_tree, const Text& other_tree);
    std::optional<Entry> find(const Text& tree, const Text& path);  // a file or folder by its path, such as src/main.cpp

    // Change a tree. Paths that cannot be placed, because something else is there, are added to `refused`.
    Text place(const Text& tree, const Placements& files, Texts& refused);

private:
    using Folder = std::map<Text, Entry>;
    const Folder& folder(const Text& id);
    void compare(const Text& one, const Text& other, const Text& prefix, Changed& found);
    Text place_in(const Text& tree, const Placements& files, const Text& prefix, Texts& refused);
    Text write_folder(const Folder& entries);

    fs::path repository_;
    std::unique_ptr<Helper> reader_;
    std::map<Text, Folder> folders_;  // trees already read
};

}  // namespace jobs
