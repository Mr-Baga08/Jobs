// Replay the real merges of a repository. Where Git merges cleanly, uniting must give exactly Git's files.
// Usage: replay REPOSITORY [--show]
#include <algorithm>
#include <chrono>
#include <iostream>
#include <map>
#include <set>

#include "links.hpp"
#include "repository.hpp"

using namespace jobs;

int main(int count, char** arguments) {
    fs::path source = arguments[1];
    TemporaryFolder temporary;
    const bool show = count > 2;
    Repository git(temporary.path / "store", source);
    git.output({"fetch", "--quiet", "--no-tags", fs::absolute(source).string(), "+refs/*:refs/source/*"});
    std::map<Text, int> totals;
    std::set<Text> seen;
    double slowest = 0, spent = 0;
    for (const Text& line : split(git.output({"log", "--all", "--merges", "--format=%H %P"}), '\n')) {
        Texts ids = split(line, ' ');
        if (ids.size() != 3 || !seen.insert(ids[1] + ids[2]).second) continue;
        if (git.contains(ids[1], ids[2]) || git.contains(ids[2], ids[1])) continue;
        Text bases = git.output({"merge-base", "--all", ids[1], ids[2]}, {0, 1});
        if (bases.empty()) continue;

        auto start = std::chrono::steady_clock::now();
        Merge ours = git.merge(ids[1], ids[2]);
        double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        slowest = std::max(slowest, seconds), spent += seconds;
        Merge swapped = git.merge(ids[2], ids[1]);
        if (swapped.tree != ours.tree || swapped.conflicts != ours.conflicts) ++totals["WRONG: order changed the answer"];

        Result theirs = run_git(git.path(), {"merge-tree", "--write-tree", ids[1], ids[2]}, {0, 1});
        Text tree = split(theirs.out, '\n')[0], verdict;
        if (theirs.exit_code == 0) {
            verdict = !ours.conflicts.empty() ? "Git clean: refused" : ours.tree == tree ? "Git clean: same files" : "Git clean: DIFFERENT";
            const Text base = split(bases, '\n')[0];
            auto found = links(git, tree, footprint(git.objects, git.objects.tree_of(base), git.objects.tree_of(ids[1])),
                               footprint(git.objects, git.objects.tree_of(base), git.objects.tree_of(ids[2])), "the other");
            Changed repaired = git.objects.difference(tree, git.objects.tree_of(ids[0]));
            Text kind = repaired.empty() ? "warnings: merge was right" : "warnings: people changed the merge";
            ++totals[kind], totals[kind + ", warned"] += !found.empty();
            if (show && (!found.empty() || !repaired.empty())) {
                std::cout << ids[0].substr(0, 10) << (repaired.empty() ? " right   " : " REPAIRED") << " changed:";
                for (auto& [path, change] : repaired) std::cout << " " << path;
                std::cout << "\n";
                for (const Text& link : found) std::cout << "     " << link << "\n";
            }
        } else {
            verdict = ours.conflicts.empty() ? "Git stopped: united" : "Git stopped: refused too";
            if (ours.conflicts.empty() && ours.tree == git.objects.tree_of(ids[0])) ++totals["  united exactly as people did"];
        }
        ++totals[verdict];
        if (show && (verdict.ends_with("DIFFERENT") || verdict.ends_with("clean: refused")))
            std::cout << verdict << " " << ids[0] << " " << join(ours.conflicts, " ") << "\n";
    }
    for (auto& [name, number] : totals) std::cout << number << "\t" << name << "\n";
    std::cout << spent << " s in total, slowest " << slowest << " s\n";
}
