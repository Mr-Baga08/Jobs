// The commits of some changes that have not reached the target branch yet, read once and then kept in memory.
#pragma once
#include <map>
#include <optional>

#include "repository.hpp"

namespace jobs {

inline constexpr View BRING_IN = "bring in ";  // the message of a commit that takes over another change

// Work that a change took over from another change, with `update --with`.
struct Source {
    Text change, commit;
};

class History {
public:
    History(Repository& git, const Texts& heads, const Text& target_commit);

    bool contains(const Text& head, const Text& ancestor) const;  // neither may have landed
    Texts starts(const Text& head) const;  // the commits of the target branch that this work began from
    std::vector<Source> sources(const Text& head) const;

private:
    struct Commit {
        Texts parents;
        std::optional<Source> source;
    };
    Texts walk(const Text& head) const;  // the commit and everything before it that has not landed
    std::map<Text, Commit> commits_;
};

}  // namespace jobs
