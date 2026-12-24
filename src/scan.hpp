// Read source code just far enough to tell code from comments and text, and to count open brackets.
#pragma once
#include <optional>

#include "base.hpp"

namespace jobs {

struct Language {
    bool python = false;
    bool semicolons = false;  // statements end with ; or }, not with the line
    bool hash_comments = false;
    bool preprocessor = false;
    bool javascript = false;  // has `templates` and /patterns/
    bool markup = false;      // may hold HTML, where an apostrophe is only an apostrophe
    bool structured_text = false;  // PLC code, with (* comments *)
    bool basic = false;            // B&R's Automation Basic, where ; begins a comment
    bool lifetimes = false;   // Rust's 'a
};
std::optional<Language> language_of(const Text& path);

struct ScannedLine {
    Text code;               // without comments and surrounding blanks
    size_t indent = 0;
    int depth = 0;           // brackets still open after this line
    bool continues = false;  // begins inside a bracket or a longer text, or after a backslash
};

// Nothing if the brackets do not match or a text never ends.
std::optional<std::vector<ScannedLine>> scan(View text, const Language& language);

}  // namespace jobs
