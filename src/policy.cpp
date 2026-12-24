#include "policy.hpp"

#include <sys/stat.h>

#include <algorithm>

#include "settings.hpp"

namespace jobs {

// Take one setting out of a table, so that whatever is left over at the end is a mistake.
template <typename Kind>
static void take(Table& table, const Text& name, Kind& target) {
    auto found = table.find(name);
    if (found == table.end()) return;
    auto* value = std::get_if<Kind>(&found->second);
    if (!value) throw Error(name + " has the wrong kind of value");
    target = *value;
    table.erase(found);
}

static void refuse_leftovers(const Table& table) {
    // A misspelled rule would otherwise be silently ignored.
    if (!table.empty()) throw Error("unknown setting " + table.begin()->first);
}

static Check read_check(Table table) {
    Check check;
    take(table, "name", check.name);
    take(table, "command", check.command);
    take(table, "timeout_seconds", check.timeout_seconds);
    take(table, "memory_mb", check.memory_mb);
    take(table, "processes", check.processes);
    take(table, "cpu_percent", check.cpu_percent);
    take(table, "allow_skips", check.allow_skips);
    take(table, "required_tests", check.required_tests);
    take(table, "inputs", check.inputs);
    refuse_leftovers(table);
    if (check.name.empty() || !std::ranges::all_of(check.name, [](char c) { return is_word(c) || c == '-'; }))
        throw Error("invalid check name '" + check.name + "'");
    if (check.command.empty()) throw Error(check.name + " needs a command");
    for (Text& input : check.inputs) {
        while (input.size() > 1 && input.ends_with('/')) input.pop_back();
        if (input.empty() || input.starts_with('/') || std::ranges::any_of(split(input, '/'), [](const Text& part) { return part.empty() || part == "." || part == ".."; }))
            throw Error(check.name + ": inputs are paths inside the repository, such as src or tests/unit: '" + input + "'");
    }
    if (std::min({check.timeout_seconds, check.memory_mb, check.processes, check.cpu_percent}) < 1)
        throw Error(check.name + ": limits must be positive whole numbers");
    return check;
}

static void describe_contents(const fs::path& folder, Text& identity) {
    if (!fs::is_directory(folder)) throw Error("trusted_dir " + folder.string() + " is not a folder");
    std::vector<fs::path> files;
    for (const auto& entry : fs::recursive_directory_iterator(folder)) {
        if (entry.is_symlink()) throw Error("trusted_dir must not contain symbolic links: " + entry.path().string());
        if (entry.is_regular_file()) files.push_back(entry.path());
    }
    std::ranges::sort(files);
    for (const fs::path& file : files) {
        auto mode = static_cast<unsigned>(fs::status(file).permissions());
        identity += fs::relative(file, folder).string() + '\0' + std::to_string(mode) + '\0' + sha256_of_file(file) + '\0';
    }
}

// Identify a large folder, such as a virtual environment, by its file names, sizes and times.
static void describe_listing(const fs::path& folder, Text& identity) {
    if (!folder.is_absolute() || !fs::is_directory(folder))
        throw Error("read_only needs the full path of a folder: " + folder.string());
    Texts files;
    for (const auto& entry : fs::recursive_directory_iterator(folder)) {
        struct stat details;
        if (entry.is_directory() && !entry.is_symlink()) continue;
        if (lstat(entry.path().c_str(), &details)) throw Error("cannot read " + entry.path().string());
        files.push_back(entry.path().string() + '\0' + std::to_string(details.st_size) + '\0' +
                        std::to_string(details.st_mtim.tv_sec) + '.' + std::to_string(details.st_mtim.tv_nsec) + '\0');
    }
    std::ranges::sort(files);
    identity += join(files, "");
}

Policy load_policy(const fs::path& path) {
    try {
        Policy policy{.path = path};
        Text content = read_file(path), trusted;
        Settings settings = parse_settings(content);
        take(settings.top, "trusted_dir", trusted);
        take(settings.top, "read_only", policy.read_only);
        take(settings.top, "approvals", policy.approvals);
        take(settings.top, "test_after_submit", policy.test_after_submit);
        take(settings.top, "land", policy.land);
        refuse_leftovers(settings.top);
        if (policy.approvals < 0) throw Error("approvals must not be negative");
        for (auto& [name, table] : settings.tables) {
            if (name != "checks") throw Error("unknown table " + name);
            Check check = read_check(std::move(table));
            if (std::ranges::any_of(policy.checks, [&](const Check& other) { return other.name == check.name; }))
                throw Error("check names must be unique");
            policy.checks.push_back(std::move(check));
        }
        Text identity = content + '\0';
        if (!trusted.empty()) describe_contents(policy.trusted_folder.emplace(path.parent_path() / trusted), identity);
        for (const Text& folder : policy.read_only) describe_listing(folder, identity);
        policy.digest = sha256(identity);
        return policy;
    } catch (const std::exception& problem) {
        throw Error("cannot use policy " + path.string() + ": " + problem.what());
    }
}

}  // namespace jobs
