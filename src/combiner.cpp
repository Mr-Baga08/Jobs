#include "combiner.hpp"

#include <algorithm>

namespace jobs {

static const Text SAFETY = "may change a safety program, which a qualified person must review";

Combiner::Combiner(Checker& checker, const Text& project, const Text& target)
    : checker_(checker), project_(project), target_(target), git_(checker.repository(project)) {
    base_ = git_.import_branch(target);
    base_tree_ = git_.objects.tree_of(base_);
    auto changes = checker.store().submitted_changes(project, target);
    Texts heads;
    for (Row& change : changes) heads.push_back(change["submitted"]);
    history_.emplace(git_, heads, base_);
    for (Row& change : changes) {
        const Text name = change["name"];
        proposals_[name] = prepare(change["submitted"]);
        Merge with_target = unite({name});
        if (with_target.conflicts.empty() && with_target.tree == base_tree_) mark_landed(name, change["submitted"]);
        else submitted_.push_back(name);
    }
}

// The target already holds this change's work, whoever put it there.
void Combiner::mark_landed(const Text& name, const Text& version) {
    proposals_.erase(name);
    auto latest = checker_.store().latest_outcome(project_, name);
    if (!latest || (*latest)["version"] != version || (*latest)["outcome"] != "landed")
        checker_.store().save_outcome(project_, name, version, "landed", "already in " + target_, latest ? (*latest)["run"] : "");
}

Combiner::Proposal Combiner::prepare(const Text& head) {
    Proposal proposal{.head = head, .sources = history_->sources(head)};
    Texts starts = history_->starts(head);
    if (starts.size() > 1) starts = git_.merge_bases(base_, head);  // some of them may contain others
    const Text start = git_.common_tree(starts), end = git_.objects.tree_of(head);

    // Rebuild what the change was built on. Whatever differs from that is the change's own work.
    Text built_on = git_.commit(start, starts, "What a change was built on", {});
    bool separate = true;
    Footprint earlier;
    for (const Source& source : proposal.sources) {
        Merge merge = git_.merge(built_on, source.commit);
        separate = separate && merge.conflicts.empty();
        built_on = git_.commit(merge.tree, {built_on, source.commit}, "What a change was built on", {});
    }
    const Text own_start = git_.objects.tree_of(built_on);
    proposal.footprint = footprint(git_.objects, separate ? own_start : start, end);
    proposal.needs_review = changes_safety(git_.objects, start, end);
    if (!separate) return proposal;

    Merge alone = unite_trees(git_.objects, own_start, {base_tree_, end});
    bool relies = !proposal.sources.empty() && relies_on(proposal.footprint, footprint(git_.objects, start, own_start));
    if (alone.conflicts.empty() && !relies) proposal.alone = alone.tree;
    if (proposal.alone) proposal.needs_review = changes_safety(git_.objects, own_start, end);
    return proposal;
}

// The named changes that can only be taken with their history, together with the changes that they took over work from.
Combiner::Names Combiner::whole(const Names& names) const {
    Names found;
    for (const Text& name : names)
        if (!proposals_.at(name).alone) found.insert(name);
    for (size_t before = 0; before != found.size();) {
        before = found.size();
        for (const Text& name : Names(found))
            for (const Source& source : proposals_.at(name).sources)
                if (names.contains(source.change)) found.insert(source.change);
    }
    return found;
}

// The target with these changes in it. The order of the names never matters.
Merge Combiner::unite(const Names& names) {
    Names with_history = whole(names);
    Texts sides, conflicts;
    for (const Text& name : names)
        if (!with_history.contains(name)) sides.push_back(*proposals_.at(name).alone);
    Text together = base_;
    for (const Text& name : with_history) {
        const Text& head = proposals_.at(name).head;
        Merge merge = git_.merge(together, head);
        append(conflicts, merge.conflicts);
        together = git_.commit(merge.tree, {together, head}, "Changes that build on each other", {});
    }
    sides.push_back(git_.objects.tree_of(together));
    Merge merge = unite_trees(git_.objects, base_tree_, sides);
    append(merge.conflicts, conflicts);
    return merge;
}

Combiner::Combination Combiner::combine(const std::optional<std::set<Text>>& only) {
    FileLock held = checker_.lock(project_);
    run_.clear();
    if (only) std::erase_if(submitted_, [&](const Text& name) { return !only->contains(name); });
    Names chosen;
    Texts names;
    for (const Text& name : submitted_) {
        if (proposals_.at(name).needs_review) outcomes_[name] = {name, "held", SAFETY, {}};
        else names.push_back(name);
    }
    if (!names.empty()) chosen = settle({}, names);
    Combination combination{run_, {}};
    for (const Text& name : submitted_) {
        Outcome& outcome = outcomes_[name];
        if (outcome.outcome == "included") outcome.reason = explain(name, chosen);
        outcome.related = related(name);
        combination.changes.push_back(outcome);
        checker_.store().save_outcome(project_, name, proposals_.at(name).head, outcome.outcome, outcome.reason, run_);
    }
    return combination;
}

// Add the named changes to a set that already passes. Returns the new passing set.
//
// Test them all at once. Only if that fails, split them in half to find the ones to set aside. Whatever is returned has
// itself been tested, so the answer never rests on separate passes.
Combiner::Names Combiner::settle(const Names& chosen, const Texts& names) {
    Names wider = add(chosen, names);
    if (wider == chosen) return chosen;
    Run run = checker_.verify(git_, project_, target_, base_, commit(wider));
    if (run.verified) {
        run_ = run.id;
        return wider;
    }
    require_working_target();
    if (names.size() == 1) {
        outcomes_[names[0]] = {names[0], "failed", "see run " + run.id, {}};
        return chosen;
    }
    auto middle = names.begin() + std::ssize(names) / 2;
    return settle(settle(chosen, {names.begin(), middle}), {middle, names.end()});
}

// Add as many of the named changes as can be united with the chosen ones.
Combiner::Names Combiner::add(Names chosen, const Texts& names) {
    Names all = chosen;
    all.insert(names.begin(), names.end());
    const bool fits = unite(all).conflicts.empty();
    for (const Text& name : names) {
        Names wider = chosen;
        wider.insert(name);
        Texts conflicts = fits ? Texts() : unite(wider).conflicts;
        outcomes_[name] = {name, conflicts.empty() ? "included" : "conflict", join(conflicts, ", "), {}};
        if (conflicts.empty()) chosen = std::move(wider);
    }
    return chosen;
}

// One commit on top of the target. It names a change as a parent only if all of that change's history is in it.
Text Combiner::commit(const Names& names) {
    const Names with_history = whole(names);
    std::set<Text> complete;  // a set, so that the same changes always give the same commit
    for (const Text& name : names) {
        const Proposal& proposal = proposals_.at(name);
        bool has_everything = with_history.contains(name) || std::ranges::all_of(proposal.sources, [&](const Source& source) {
            return names.contains(source.change) && history_->contains(proposals_.at(source.change).head, source.commit);
        });
        if (has_everything) complete.insert(proposal.head);
    }
    Texts parents = {base_};
    append(parents, complete);
    return git_.pinned_commit(unite(names).tree, parents, "Combine " + join({names.begin(), names.end()}, ", "));
}

void Combiner::require_working_target() {
    Run run = checker_.verify(git_, project_, target_, base_, base_);
    if (!run.stale.empty()) throw Error(join(run.stale, "; ") + " while combining; combine again");
    if (!run.verified) throw Error(target_ + " does not pass on its own, so no change can be judged; see run " + run.id);
}

// Say which work of unincluded changes came along, or was left out.
Text Combiner::explain(const Text& name, const Names& chosen) const {
    const Proposal& proposal = proposals_.at(name);
    Names missing;
    for (const Source& source : proposal.sources)
        if (!chosen.contains(source.change)) missing.insert(source.change);
    if (missing.empty()) return "";
    return (proposal.alone ? "without " : "needs and includes ") + join({missing.begin(), missing.end()}, ", ");
}

Texts Combiner::related(const Text& name) {
    Texts found;
    auto mine = proposals_.find(name);
    if (mine == proposals_.end()) return found;
    if (mine->second.needs_review) found.push_back(SAFETY);
    const Texts with_target = unite({name}).conflicts;
    for (const Text& path : with_target) found.push_back("conflicts with " + target_ + " in " + path);
    for (const Text& other : submitted_) {
        if (other == name) continue;
        const Proposal& theirs = proposals_.at(other);
        if (history_->contains(mine->second.head, theirs.head)) {
            found.push_back("builds on " + other);
        } else if (!history_->contains(theirs.head, mine->second.head)) {
            Names known(with_target.begin(), with_target.end());
            const Merge alone = unite({other}), both = unite({name, other});
            known.insert(alone.conflicts.begin(), alone.conflicts.end());
            for (const Text& path : both.conflicts)
                if (!known.contains(path)) found.push_back("conflicts with " + other + " in " + path);
            for (const Text& path : both.same_lines)
                if (std::ranges::count(alone.same_lines, path) == 0) found.push_back("edits the same lines as " + other + " in " + path);
            for (const Text& link : links(git_, both.tree, mine->second.footprint, theirs.footprint, other)) found.push_back(link);
        }
    }
    return found;
}

}  // namespace jobs
