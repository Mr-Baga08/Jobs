// Read a command line such as: check shop feature --target main --json
#pragma once
#include <map>

#include "base.hpp"

namespace jobs {

struct UsageError : Error {
    using Error::Error;
};

struct Option {
    Text name;         // such as "--target"
    Text placeholder;  // what its value is called, or empty for a switch
    Text preset;       // the value if it is not given
    bool required = false;
};

class Arguments {
public:
    // Throws a UsageError that says what is wrong. A value in [brackets] may be left out,
    // and a last value such as TEXT... takes all remaining words.
    Arguments(const Texts& words, const Texts& values, const std::vector<Option>& options);

    Text operator[](const Text& name) const;  // a value or an option; empty if it was not given
    bool has(const Text& name) const { return given_.contains(name); }

private:
    std::map<Text, Text> given_;
};

}  // namespace jobs
