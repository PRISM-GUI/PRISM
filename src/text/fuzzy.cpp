#include <prism/text/fuzzy.hpp>

#include <cctype>
#include <limits>

namespace prism::text {

namespace {
bool is_word_byte(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || (c & 0x80); }
char fold(char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); }
bool is_upper(char c) { return std::isupper(static_cast<unsigned char>(c)) != 0; }
bool is_lower(char c) { return std::islower(static_cast<unsigned char>(c)) != 0; }

// A letter right after the last one outweighs one at a word start: "st" is std before size_t.
constexpr int matched = 1, at_start = 8, at_word_start = 6, consecutive = 8, same_case = 1;

// simplify: a longer label takes the greedy alignment, so a minified line does not cost
// |typed| x |label| cells; paths and identifiers are far shorter. Upgrade: a banded DP.
constexpr std::size_t dp_limit = 1024;

constexpr int none = std::numeric_limits<int>::min();

int letter_score(std::string_view typed, std::size_t i, std::string_view label, std::size_t j) {
    return matched + (j == 0 ? at_start : is_word_start(label, j) ? at_word_start : 0)
         + (label[j] == typed[i] ? same_case : 0);
}

std::optional<FuzzyMatch> greedy(std::string_view typed, std::string_view label) {
    FuzzyMatch m{0, {}};
    std::size_t j = 0;
    for (std::size_t i = 0; i < typed.size(); ++i, ++j) {
        while (j < label.size() && fold(label[j]) != fold(typed[i])) ++j;
        if (j == label.size()) return std::nullopt;
        const bool run = !m.positions.empty() && m.positions.back() + 1 == j;
        m.score += letter_score(typed, i, label, j) + (run ? consecutive : 0);
        m.positions.push_back(j);
    }
    return m;
}

// best[i][j]: the best score with typed[i] on label[j], and from[i][j]: where typed[i-1] was.
struct Table {
    std::size_t cols;
    std::vector<int> best, from;
    Table(std::size_t rows, std::size_t cols) : cols(cols), best(rows * cols, none), from(rows * cols, -1) {}
    int& score(std::size_t i, std::size_t j) { return best[i * cols + j]; }
    int& prev(std::size_t i, std::size_t j) { return from[i * cols + j]; }
};

void fill_row(Table& t, std::string_view typed, std::string_view label, std::size_t i) {
    int far_best = none, far_at = -1;   // best of the previous row over columns < j - 1
    for (std::size_t j = 0; j < label.size(); ++j) {
        if (i > 0 && j >= 2 && t.score(i - 1, j - 2) > far_best) far_best = t.score(i - 1, j - 2), far_at = static_cast<int>(j - 2);
        if (fold(label[j]) != fold(typed[i])) continue;
        const int base = letter_score(typed, i, label, j);
        if (i == 0) { t.score(i, j) = base; continue; }
        const int diagonal = j > 0 && t.score(i - 1, j - 1) != none ? t.score(i - 1, j - 1) + consecutive : none;
        if (diagonal == none && far_best == none) continue;
        const bool take_diagonal = diagonal >= far_best;
        t.score(i, j) = base + (take_diagonal ? diagonal : far_best);
        t.prev(i, j) = take_diagonal ? static_cast<int>(j - 1) : far_at;
    }
}

std::vector<std::size_t> backtrack(Table& t, std::size_t rows, std::size_t end) {
    std::vector<std::size_t> positions(rows);
    int j = static_cast<int>(end);
    for (std::size_t i = rows; i-- > 0;) {
        positions[i] = static_cast<std::size_t>(j);
        j = t.prev(i, static_cast<std::size_t>(j));
    }
    return positions;
}

FuzzyMatch best_alignment(std::string_view typed, std::string_view label) {
    Table t(typed.size(), label.size());
    for (std::size_t i = 0; i < typed.size(); ++i) fill_row(t, typed, label, i);
    std::size_t end = 0;
    for (std::size_t j = 0; j < label.size(); ++j)
        if (t.score(typed.size() - 1, j) > t.score(typed.size() - 1, end)) end = j;
    return {t.score(typed.size() - 1, end), backtrack(t, typed.size(), end)};
}
} // namespace

bool is_word_start(std::string_view s, std::size_t j) {
    return j > 0 && (!is_word_byte(s[j - 1]) || s[j - 1] == '_' || (is_lower(s[j - 1]) && is_upper(s[j])));
}

std::optional<FuzzyMatch> fuzzy_match(std::string_view typed, std::string_view label) {
    auto first = greedy(typed, label);
    if (!first || typed.empty() || label.size() > dp_limit) return first;
    return best_alignment(typed, label);
}

std::optional<int> fuzzy_score(std::string_view typed, std::string_view label) {
    const auto m = fuzzy_match(typed, label);
    return m ? std::optional<int>(m->score) : std::nullopt;
}

} // namespace prism::text
