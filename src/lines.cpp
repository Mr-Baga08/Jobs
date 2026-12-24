#include "lines.hpp"

#include <algorithm>
#include <span>
#include <unordered_map>

namespace jobs {

Lines split_lines(View text) {
    Lines lines;
    while (!text.empty()) {
        size_t size = std::min(text.find('\n'), text.size() - 1) + 1;
        lines.push_back(text.substr(0, size));
        text.remove_prefix(size);
    }
    return lines;
}

Lines split_words(View text) {
    Lines words;
    while (!text.empty()) {
        auto is_digit = [&](size_t at) { return at < text.size() && text[at] >= '0' && text[at] <= '9'; };
        size_t size = 1;
        if (text[0] == ' ') size = std::min(text.find_first_not_of(' '), text.size());
        else if (is_word(text[0]))
            while (size < text.size() && (is_word(text[size]) || (View(".-:/").contains(text[size]) && is_digit(size - 1) && is_digit(size + 1))))
                ++size;
        words.push_back(text.substr(0, size));
        text.remove_prefix(size);
    }
    return words;
}

using Numbers = std::span<const int>;  // equal lines have equal numbers, so comparing them is fast
using Marks = std::span<char>;         // marks the lines that were removed or added

namespace {
// Myers' algorithm in linear memory: find the middle of a shortest edit path, then solve both halves.
class Differ {
public:
    explicit Differ(size_t size) : center_(static_cast<long>(size) + 1), forward_(2 * size + 3), backward_(2 * size + 3) {}

    void solve(Numbers a, Numbers b, Marks removed, Marks added) {
        while (!a.empty() && !b.empty() && a.front() == b.front()) drop_first(a, b, removed, added);
        while (!a.empty() && !b.empty() && a.back() == b.back()) drop_last(a, b, removed, added);
        if (a.empty() || b.empty()) {
            std::ranges::fill(removed, 1);
            std::ranges::fill(added, 1);
            return;
        }
        auto [x, y] = middle(a, b);
        solve(a.first(x), b.first(y), removed.first(x), added.first(y));
        solve(a.subspan(x), b.subspan(y), removed.subspan(x), added.subspan(y));
    }

private:
    static void drop_first(Numbers& a, Numbers& b, Marks& removed, Marks& added) {
        a = a.subspan(1), b = b.subspan(1), removed = removed.subspan(1), added = added.subspan(1);
    }
    static void drop_last(Numbers& a, Numbers& b, Marks& removed, Marks& added) {
        a = a.first(a.size() - 1), b = b.first(b.size() - 1);
        removed = removed.first(a.size()), added = added.first(b.size());
    }

    // The furthest point that a path with one more edit reaches on a diagonal.
    static long furthest(const std::vector<long>& reach, long at, long diagonal, long edits) {
        bool down = diagonal == -edits || (diagonal != edits && reach[at - 1] < reach[at + 1]);
        return down ? reach[at + 1] : reach[at - 1] + 1;
    }

    // Walk from both ends until the two paths meet.
    std::pair<size_t, size_t> middle(Numbers a, Numbers b) {
        const long n = std::ssize(a), m = std::ssize(b), difference = n - m;
        forward_[center_ + 1] = backward_[center_ + 1] = 0;
        for (long edits = 0;; ++edits) {
            for (long k = -edits; k <= edits; k += 2) {
                long x = furthest(forward_, center_ + k, k, edits);
                while (x < n && x - k < m && x >= 0 && x - k >= 0 && a[x] == b[x - k]) ++x;
                forward_[center_ + k] = x;
                long other = difference - k;
                if (difference % 2 && std::abs(other) < edits && x + backward_[center_ + other] >= n) return point(x, x - k, n, m);
            }
            for (long k = -edits; k <= edits; k += 2) {
                long x = furthest(backward_, center_ + k, k, edits);
                while (x < n && x - k < m && x >= 0 && x - k >= 0 && a[n - 1 - x] == b[m - 1 - x + k]) ++x;
                backward_[center_ + k] = x;
                long other = difference - k;
                if (difference % 2 == 0 && std::abs(other) <= edits && x + forward_[center_ + other] >= n)
                    return point(n - x, m - x + k, n, m);
            }
        }
    }

    static std::pair<size_t, size_t> point(long x, long y, long n, long m) {
        return {static_cast<size_t>(std::clamp(x, 0L, n)), static_cast<size_t>(std::clamp(y, 0L, m))};
    }

    long center_;
    std::vector<long> forward_, backward_;
};
}  // namespace

// A block of changed lines can often slide up or down without changing the result. Like Git, move each block as far
// down as it goes, unless it then no longer sits beside a change in the other text.
static void settle(Numbers lines, Marks changed, Marks other) {
    const long size = std::ssize(lines);
    auto is_set = [](Marks marks, long at) { return at >= 0 && at < std::ssize(marks) && marks[at]; };
    long end = 0, j = 0;  // j is the matching place in the other text
    while (true) {
        for (; end < size && !changed[end]; ++end)
            while (is_set(other, j++)) {}
        if (end == size) return;
        long start = end, length, beside;
        while (is_set(changed, end)) ++end;
        while (is_set(other, j)) ++j;
        auto slide_up = [&] {
            changed[--start] = 1, changed[--end] = 0;
            while (is_set(other, --j)) {}
        };
        do {
            length = end - start;
            while (start > 0 && lines[start - 1] == lines[end - 1]) {
                slide_up();
                while (is_set(changed, start - 1)) --start;
            }
            beside = is_set(other, j - 1) ? end : size;
            while (end < size && lines[start] == lines[end]) {
                changed[start++] = 0, changed[end++] = 1;
                while (is_set(changed, end)) ++end;
                while (is_set(other, ++j)) beside = end;
            }
        } while (length != end - start);
        while (beside < end) slide_up();
    }
}

std::vector<Edit> edits_between(const Lines& before, const Lines& after) {
    std::unordered_map<View, int> known;
    auto number = [&](const Lines& lines) {
        std::vector<int> numbers;
        for (View line : lines) numbers.push_back(known.try_emplace(line, static_cast<int>(known.size())).first->second);
        return numbers;
    };
    std::vector<int> a = number(before), b = number(after);
    std::vector<char> removed(a.size()), added(b.size());
    Differ(a.size() + b.size()).solve(a, b, removed, added);
    settle(a, removed, added);
    settle(b, added, removed);

    std::vector<Edit> edits;
    for (size_t i = 0, j = 0; i < a.size() || j < b.size();) {
        Edit edit{i, i, {}};
        while (i < a.size() && removed[i]) edit.end = ++i;
        while (j < b.size() && added[j]) edit.lines.push_back(after[j++]);
        if (edit.start != edit.end || !edit.lines.empty()) edits.push_back(std::move(edit));
        else ++i, ++j;
    }
    return edits;
}

}  // namespace jobs
