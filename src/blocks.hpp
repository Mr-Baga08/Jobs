// Divide a source file into blocks: each function, method, class heading and other statement, together with the blank
// lines and comments above it. Joining the blocks gives the file back exactly.
#pragma once
#include <optional>

#include "lines.hpp"

namespace jobs {

struct Block {
    Text name;     // unique in its file, such as "Stock/def size"
    View text;     // points into the text that was divided
    bool movable;  // definitions and imports: their order relative to each other does not matter
    Text defines;  // what the rest of the code calls it, such as "size"; empty for other blocks
    Text container;  // the name of the block that this is a part of, such as "class Stock", if any
    bool operator==(const Block&) const = default;
};
using Blocks = std::vector<Block>;

// A block while it is found: where it ends instead of its text.
struct Part {
    Text name;
    bool movable;
    size_t last_line;  // counted from 1
    Text defines = "";
    Text container = "";
};

// Nothing if the language is unknown or the file cannot be divided safely. The path gives the language.
std::optional<Blocks> divide(View text, const Text& path);

}  // namespace jobs
