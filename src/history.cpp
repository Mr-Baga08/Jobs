#include "history.hpp"

#include <algorithm>
#include <set>

namespace jobs {

History::History(Repository& git, const Texts& heads, const Text& target_commit) {
    if (heads.empty()) return;
    Texts command = {"log", "--format=%H%x09%P%x09%ae%x09%s"};
    append(command, heads);
    append(command, Texts{"--not", target_commit});
    for (const Text& line : split(git.output(command), '\n')) {
        Texts fields = split(line, '\t');  // ID, parents, then what anybody could have typed: e-mail address and message
        if (fields.size() < 4) continue;
        Commit& commit = commits_[fields[0]];
        commit.parents = split(fields[1], ' ');
        if (fields[2] == "jobs@localhost" && fields[3].starts_with(BRING_IN) && commit.parents.size() == 2)
            commit.source = {fields[3].substr(BRING_IN.size()), commit.parents[1]};
    }
}

Texts History::walk(const Text& head) const {
    Texts found, waiting = {head};
    std::set<Text> seen = {head};
    while (!waiting.empty()) {
        Text id = waiting.back();
        waiting.pop_back();
        auto commit = commits_.find(id);
        if (commit == commits_.end()) continue;
        found.push_back(id);
        for (const Text& parent : commit->second.parents)
            if (seen.insert(parent).second) waiting.push_back(parent);
    }
    return found;
}

bool History::contains(const Text& head, const Text& ancestor) const {
    Texts commits = walk(head);
    return std::ranges::find(commits, ancestor) != commits.end();
}

Texts History::starts(const Text& head) const {
    if (!commits_.contains(head)) return {head};
    std::set<Text> landed;
    for (const Text& id : walk(head))
        for (const Text& parent : commits_.at(id).parents)
            if (!commits_.contains(parent)) landed.insert(parent);
    return {landed.begin(), landed.end()};
}

std::vector<Source> History::sources(const Text& head) const {
    std::vector<Source> found;
    for (const Text& id : walk(head))
        if (const auto& source = commits_.at(id).source; source && commits_.contains(source->commit)) found.push_back(*source);
    return found;
}

}  // namespace jobs
