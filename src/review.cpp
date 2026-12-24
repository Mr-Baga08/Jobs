#include "review.hpp"

#include <algorithm>
#include <set>

#include "land.hpp"
#include "plane.hpp"

namespace jobs {

static constexpr size_t LONGEST_COMMENT = 10'000;

Review::Review(Checker& checker, const Text& project, const Person& person)
    : checker_(checker), project_(project), person_(person), store_(checker.store()) {}

Text Review::version(const Text& name) { return submitted(name)["submitted"]; }

Row Review::submitted(const Text& name) {
    auto change = store_.change(project_, name);
    if (!change) throw Error("there is no change " + name + " in " + project_);
    if ((*change)["submitted"].empty()) throw Error(name + " has not been submitted yet");
    return *change;
}

Text Review::difference(const Text& name) {
    Row change = submitted(name);
    Repository git = checker_.repository(project_);
    const Text start = git.common_tree(git.merge_bases(git.import_branch(change["target"]), change["submitted"]));
    return git.output({"diff", "--no-color", "--no-ext-diff", "--no-textconv", "--find-renames", start, change["submitted"]}) + "\n";
}

void Review::comment(const Text& name, const Text& text) {
    if (trim(text).empty()) throw Error("a comment needs some text");
    if (std::ranges::any_of(text, [](unsigned char c) { return (c < ' ' && c != '\n' && c != '\t') || c == 0x7f; }))
        throw Error("a comment can not hold control characters");  // they could fool the terminal of whoever reads it
    if (text.size() > LONGEST_COMMENT) throw Error("this comment is too long");
    store_.add_note(project_, name, submitted(name)["submitted"], person_.name, "comment", trim(text));
    store_.record({person_.name, project_, "comment", name, ""});
}

void Review::approve(const Text& name, const Text& version) {
    Row change = submitted(name);
    if (change["owner"] == person_.name) throw Error("somebody else must approve " + name + ", because it is yours");
    if (change["submitted"] != version) throw Error("the submitted version of " + name + " is " + change["submitted"] + "; read that one first and give its full ID");
    store_.add_note(project_, name, version, person_.name, "approve", "");
    store_.record({person_.name, project_, "approve", name, version});
    land_after_approval(checker_, project_, change["target"]);
    tell_plane(checker_, project_);
}

Texts Review::approved_by(const Text& name, const Text& version) {
    std::set<Text> people;
    for (Row& note : notes(name))
        if (note["kind"] == "approve" && note["version"] == version) people.insert(note["person"]);
    return {people.begin(), people.end()};
}

static size_t approvals_needed(Checker& checker, const Text& project) {
    return static_cast<size_t>(load_policy(checker.project(project)["policy"]).approvals);
}

bool has_approvals(Checker& checker, const Text& project, const Text& change, const Text& version) {
    return Review(checker, project, {"", false}).approved_by(change, version).size() >= approvals_needed(checker, project);
}

void require_approvals(Checker& checker, const Run& run) {
    const size_t needed = approvals_needed(checker, run.project);
    if (needed == 0) return;
    auto included = checker.store().included_in(run.id);
    if (included.empty()) throw Error("run " + run.id + " did not come from combining submitted changes, so nobody could approve it");
    for (Row& change : included)
        if (size_t given = Review(checker, run.project, {"", false}).approved_by(change["change"], change["version"]).size(); given < needed)
            throw Error(change["change"] + " has " + std::to_string(given) + " of the " + std::to_string(needed) + " approvals it needs");
}

}  // namespace jobs
