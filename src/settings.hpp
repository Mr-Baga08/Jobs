// Read the part of TOML that a policy needs: key = value lines and [[table]] headings. Values are texts, whole numbers,
// true, false and lists of texts. Everything else is refused with its line number, never guessed.
#pragma once
#include <map>
#include <variant>

#include "base.hpp"

namespace jobs {

using Value = std::variant<Text, long, bool, Texts>;
using Table = std::map<Text, Value>;

struct Settings {
    Table top;
    std::vector<std::pair<Text, Table>> tables;  // each [[name]] heading and what follows it
};

Settings parse_settings(View text);

}  // namespace jobs
