// What changed between two texts, line by line.
#pragma once
#include <compare>

#include "base.hpp"

namespace jobs {

using Lines = std::vector<View>;  // each line keeps its line feed; they point into the text they came from

// Replace lines [start, end) of the old text. An edit without lines removes; start == end inserts.
struct Edit {
    size_t start, end;
    Lines lines;
    auto operator<=>(const Edit&) const = default;
};

Lines split_lines(View text);
Lines split_words(View text);  // words, numbers such as 1.2.3 or 2026-12-19, blanks and single signs
std::vector<Edit> edits_between(const Lines& before, const Lines& after);  // in order; no two touch

}  // namespace jobs
