// Find what connects two changes that a text merge cannot see. Links are warnings; only tests decide.
//
// Each change is described by the definitions it removes, reshapes or adds, and by the words in the lines it edits.
// Two changes are linked when one removes or reshapes something that the other newly uses. A name counts as removed when
// its definition is gone, or when a change took out the last mention of it, such as a tag. A function is reshaped when its
// parameters differ, or when nobody calls it with the old number of arguments any more.
#pragma once
#include <map>
#include <set>

#include "repository.hpp"

namespace jobs {

using Calls = std::map<Text, std::set<size_t>>;  // name -> the numbers of arguments it is called or defined with

struct Footprint {
    Text tree;                    // the whole project with this change
    std::map<Text, Text> broken;  // name -> "removes" or "changes the parameters of"
    std::set<Text> added;         // names that did not exist before in the files it changes
    std::set<Text> used;          // every word in the lines it adds
    std::set<Text> taken_out;     // every name in the lines it removes
    Calls calls_before, calls_after;  // in the files it changes
};

Footprint footprint(Objects& objects, const Text& base_tree, const Text& changed_tree);

// One sentence part for each link, such as "uses total, which prices removes". `united` is the tree with both changes:
// a name that is still defined somewhere in it was only moved, or had a second definition, and is no link.
Texts links(Repository& git, const Text& united, const Footprint& mine, const Footprint& theirs, const Text& other);

// Whether a change touches the safety program of a PLC.
bool changes_safety(Objects& objects, const Text& base_tree, const Text& changed_tree);

// Whether `later` uses something that `earlier` adds or reshapes, so that it makes no sense without it.
bool relies_on(const Footprint& later, const Footprint& earlier);

}  // namespace jobs
