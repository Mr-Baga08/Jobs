// Unite several edits of one text, as a set: the order in which the sides are given never changes the answer.
//
// Each side is the same base text with some edits. Edits to different lines are simply all applied. Where edits touch,
// the file is divided into blocks, such as functions, and the blocks are united instead. What still touches is united word
// by word, if the edits are not next to each other.
#pragma once
#include <optional>

#include "base.hpp"

namespace jobs {

struct United {
    Text text;
    bool same_lines = false;  // sides edited different words of the same lines, so someone should read them
};

// The text with every edit of every side in it, or nothing when a person or agent must decide.
std::optional<United> unite_texts(const Text& base, const Texts& sides, const Text& path);

}  // namespace jobs
