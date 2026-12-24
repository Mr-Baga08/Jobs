// Find the largest set of submitted changes that works together, without letting one bad change block the rest.
//
// Every change is turned into edits to the target branch. A set of changes is then united all at once, so the same set
// always gives the same code, whatever the order in which it was submitted.
//
// A change to the safety program of a PLC is never combined with anything: a qualified person has to review it.
#pragma once
#include <set>

#include "changes.hpp"
#include "history.hpp"
#include "links.hpp"

namespace jobs {

struct Outcome {
    Text name, outcome, reason;  // included, conflict, failed or held
    Texts related;               // what links this change to the others
};

class Combiner {
public:
    Combiner(Checker& checker, const Text& project, const Text& target);

    struct Combination {
        Text run;  // the passing run on the combined code, or empty
        std::vector<Outcome> changes;
    };
    // Test the submitted changes together; with `only`, just those of them, so that they can land without the rest.
    Combination combine(const std::optional<std::set<Text>>& only = std::nullopt);
    Texts related(const Text& name);

private:
    using Names = std::set<Text>;

    // What a change offers: only its own edits if they make sense alone, otherwise its whole history.
    struct Proposal {
        Text head;
        std::vector<Source> sources;
        std::optional<Text> alone;  // the target with only this change's own edits in it
        Footprint footprint;
        bool needs_review = false;  // it changes a safety program
    };

    Proposal prepare(const Text& head);
    void mark_landed(const Text& name, const Text& version);
    Names whole(const Names& names) const;
    Merge unite(const Names& names);
    Names add(Names chosen, const Texts& names);
    Text commit(const Names& names);
    Names settle(const Names& chosen, const Texts& names);
    void require_working_target();
    Text explain(const Text& name, const Names& chosen) const;

    Checker& checker_;
    Text project_, target_;
    Repository git_;
    Text base_, base_tree_;
    std::optional<History> history_;
    Texts submitted_;  // names, in order of first submission: if two conflict, the earlier one stays
    std::map<Text, Proposal> proposals_;
    std::map<Text, Outcome> outcomes_;
    Text run_;
};

}  // namespace jobs
