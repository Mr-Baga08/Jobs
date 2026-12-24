#include "changes.hpp"

#include <algorithm>
#include <set>

#include "history.hpp"
#include "lines.hpp"

namespace jobs {

// Only markers that Jobs wrote count: they name the commits that were merged.
static bool has_conflict_marker(const Text& content) {
    return std::ranges::any_of(split_lines(content), [](View line) {
        return (line.starts_with("<<<<<<< ") || line.starts_with(">>>>>>> ")) && trim(line).size() == 48 &&
               line.substr(8, 40).find_first_not_of("0123456789abcdef") == View::npos;
    });
}

static Text reference(const Text& name) { return "refs/jobs/changes/" + name; }

Changes::Changes(Checker& checker, const Text& project, const Person& person)
    : lock_(checker.home() / "changes.lock"),
      project_(project),
      person_(person),
      store_(checker.store()),
      git_(checker.repository(project)),
      home_(checker.home() / "workspaces" / project) {}

fs::path Changes::start(const Text& name, const Text& target, const Text& commit) {
    require_simple_name(name);
    if (store_.change(project_, name)) throw Error("change '" + name + "' already exists");
    Text base = git_.import_branch(target), head = commit.empty() ? base : git_.import_commit(commit);
    git_.merge_bases(base, head);  // refuses unrelated history
    if (person_.administrator) git_.check_out(head, folder(name), index(name));
    move(name, head, "start");
    store_.add_change(project_, name, target, person_.name);
    record("start", name, head);
    return folder(name);
}

Text Changes::save(const Text& name, const Text& message) {
    require_owner(name);
    Text current = head(name);
    if (!fs::exists(folder(name))) return current;
    Text tree = git_.record_files(folder(name), index(name));
    if (tree == git_.objects.tree_of(current)) return current;
    return move(name, git_.commit(tree, {current}, message, {name}), message);
}

std::vector<Version> Changes::history(const Text& name) {
    if (may_alter(name)) save(name);
    std::vector<Version> versions;
    for (const Text& line : split(git_.output({"reflog", "show", "--format=%H %gs", reference(name)}), '\n'))
        versions.push_back({line.substr(0, 40), line.substr(std::min<size_t>(41, line.size()))});
    return versions;
}

Text Changes::undo(const Text& name, const Text& version) {
    require_owner(name);
    auto known = history(name);
    auto is_known = [&](const Text& commit) { return std::ranges::contains(known, commit, &Version::commit); };
    Text current = head(name), chosen;
    if (version.empty()) {
        if (current == known.back().commit) throw Error("'" + name + "' is already at its first version");
        chosen = git_.output({"rev-parse", current + "^1"});
        if (!is_known(chosen)) chosen = known[1].commit;  // a push can add or replace several commits at once
    } else {
        std::set<Text> matches;
        for (const Version& it : known)
            if (it.commit.starts_with(version)) matches.insert(it.commit);
        if (matches.size() != 1) throw Error("'" + version + "' does not name one version in the history of '" + name + "'");
        chosen = *matches.begin();
    }
    record("undo", name, chosen);
    return go_to(name, chosen, "undo to " + chosen.substr(0, 12));
}

Texts Changes::update(const Text& name, const Text& other) {
    Text current = save(name), target = change(name)["target"];
    Text source = other.empty() ? git_.import_branch(target) : submitted(other);
    if (git_.contains(current, source)) return {};
    Merge merge = git_.merge(current, source, {current, source});
    Text message = Text(BRING_IN) + (other.empty() ? target : other);
    record("update", name, go_to(name, git_.commit(merge.tree, {current, source}, message, {name}), message));
    return merge.conflicts;
}

Text Changes::submit(const Text& name) {
    Text current = save(name);
    require_ready(current, change(name)["target"]);
    store_.submit_change(project_, name, current);
    record("submit", name, current);
    return current;
}

void Changes::require_ready(const Text& commit, const Text& target) {
    Text base = git_.import_branch(target), unresolved;
    git_.merge_bases(base, commit);  // refuses unrelated history
    if (git_.objects.tree_of(commit) == git_.objects.tree_of(base)) throw Error("there are no changes to submit");
    for (auto& [path, change] : git_.objects.difference(git_.objects.tree_of(base), git_.objects.tree_of(commit)))
        if (change.after && change.after->mode != "160000" && has_conflict_marker(git_.objects.read(change.after->id)))
            unresolved += "\n  " + path;
    if (!unresolved.empty()) throw Error("resolve the conflicts in these files first:" + unresolved);
}

bool Changes::receive(const Text& name, const Text& before, const Text& commit) {
    require_simple_name(name);
    const bool exists = store_.change(project_, name).has_value();
    if (exists && save(name) != before) throw Error("'" + name + "' has newer work; fetch it first");
    git_.require_no_submodules(commit);
    const Text target = exists ? change(name)["target"] : "main";
    if (exists && git_.objects.tree_of(commit) == git_.objects.tree_of(git_.import_branch(target))) {
        go_to(name, commit, "push");  // nothing of its own is left, as after keeping the other side of a conflict
        drop(name);
        return false;
    }
    require_ready(commit, target);
    go_to(name, commit, "push");
    if (!exists) store_.add_change(project_, name, "main", person_.name);
    store_.submit_change(project_, name, commit);
    record("push", name, commit);
    return true;
}

Text Changes::drop(const Text& name) {
    Text last = save(name);
    git_.output({"update-ref", "refs/jobs/dropped/" + name + "/" + last, last});
    git_.output({"update-ref", "-d", reference(name)});
    fs::remove_all(folder(name));
    fs::remove(index(name));
    store_.remove_change(project_, name);
    record("drop", name, last);
    return last;
}

Row Changes::change(const Text& name) {
    auto found = store_.change(project_, name);
    if (!found) throw Error("there is no change '" + name + "'");
    return *found;
}

bool Changes::may_alter(const Text& name) { return person_.administrator || change(name)["owner"] == person_.name; }

void Changes::require_owner(const Text& name) {
    if (may_alter(name)) return;
    const Text owner = change(name)["owner"];
    throw Error("'" + name + "' belongs to " + (owner.empty() ? "the administrator" : owner) + ", so only they can alter it");
}

void Changes::record(const Text& action, const Text& name, const Text& version) {
    store_.record({person_.name, project_, action, name, version});
}

Text Changes::submitted(const Text& name) {
    Text commit = change(name)["submitted"];
    if (commit.empty()) throw Error("'" + name + "' has not been submitted");
    return commit;
}

Text Changes::head(const Text& name) {
    change(name);
    return git_.output({"rev-parse", reference(name)});
}

Text Changes::move(const Text& name, const Text& commit, const Text& reason) {
    git_.output({"update-ref", "--create-reflog", "-m", reason, reference(name), commit});
    return commit;
}

Text Changes::go_to(const Text& name, const Text& commit, const Text& reason) {
    if (fs::exists(folder(name))) git_.check_out(commit, folder(name), index(name));
    return move(name, commit, reason);
}

}  // namespace jobs
