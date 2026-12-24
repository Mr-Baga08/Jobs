// Combine whole versions of a project. A version is a Git tree; each side is the base tree with some edits.
#pragma once
#include "objects.hpp"

namespace jobs {

struct Merge {
    Text tree;
    Texts conflicts;   // paths that nobody could combine; the tree holds the base version of these
    Texts same_lines;  // paths where sides edited different words of the same lines
};

// The order of the sides never changes the answer. With `names` for two sides, conflicted files hold both versions.
Merge unite_trees(Objects& objects, const Text& base, const Texts& sides, const Texts& names = {});

}  // namespace jobs
