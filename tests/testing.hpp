// What both unit test programs use.
#pragma once
#include <algorithm>
#include <functional>
#include <iostream>
#include <map>

#include "unite.hpp"

namespace jobs {

inline int failures = 0;

#define EXPECT(condition) \
    if (!(condition)) ++failures, std::cerr << __FILE__ << ":" << __LINE__ << ": " << #condition << "\n"

inline Text replace(Text text, View old_part, View new_part) {
    size_t at = text.find(old_part);
    if (at == Text::npos) throw Error("the test text has no " + Text(old_part));
    return text.replace(at, old_part.size(), new_part);
}

inline size_t occurrences(const Text& text, View part) {
    size_t count = 0;
    for (size_t at = text.find(part); at != Text::npos; at = text.find(part, at + 1)) ++count;
    return count;
}

inline std::optional<Text> unite(const Text& base, const Texts& sides, const Text& path) {
    auto united = unite_texts(base, sides, path);
    return united ? std::optional(united->text) : std::nullopt;
}

inline int run_tests(const std::map<Text, void (*)()>& tests) {
    int broken = 0;
    for (auto& [name, test] : tests) {
        const int before = failures;
        try {
            test();
        } catch (const std::exception& error) {
            ++failures, std::cerr << error.what() << "\n";
        }
        std::cout << (failures == before ? "ok      " : "FAILED  ") << name << "\n";
        broken += failures != before;
    }
    return broken != 0;
}

}  // namespace jobs
