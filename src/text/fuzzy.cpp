#include <prism/text/fuzzy.hpp>
#include <prism/core/case_fold.hpp>
#include <prism/core/utf8.hpp>
#include <prism/ui/text_segmentation.hpp>

#include <algorithm>
#include <limits>

namespace prism::text {

namespace {
// ASCII by hand: std::tolower and friends go through the locale, which dominates a rank over thousands of labels.
bool is_upper(char c) { return c >= 'A' && c <= 'Z'; }
bool is_lower(char c) { return c >= 'a' && c <= 'z'; }
char fold(char c) { return is_upper(c) ? static_cast<char>(c + ('a' - 'A')) : c; }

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

bool is_continuation(char c) { return (static_cast<unsigned char>(c) & 0xC0) == 0x80; }

// The bytes of the letter typed[i] starts: a lead byte and its continuations.
std::string_view letter_at(std::string_view typed, std::size_t i) {
    std::size_t n = 1;
    while (i + n < typed.size() && is_continuation(typed[i + n])) ++n;
    return typed.substr(i, n);
}

// Where `letter` is in `label` from j on, whatever its case (a letter beyond ASCII is folded by the caller); npos when it is not. A multi-byte letter
// is found by all its bytes, so one that shares its lead byte with another is not mistaken for it.
std::size_t find_letter(std::string_view letter, std::string_view label, std::size_t j) {
    if (letter.size() > 1) return label.find(letter, j);
    while (j < label.size() && fold(label[j]) != fold(letter[0])) ++j;
    return j < label.size() ? j : std::string_view::npos;
}

std::optional<FuzzyMatch> greedy(std::string_view typed, std::string_view label) {
    FuzzyMatch m{0, {}};
    std::size_t j = 0;
    for (std::size_t i = 0; i < typed.size();) {
        const auto letter = letter_at(typed, i);
        j = find_letter(letter, label, j);
        if (j == std::string_view::npos) return std::nullopt;
        for (std::size_t k = 0; k < letter.size(); ++k, ++i, ++j) {
            const bool run = !m.positions.empty() && m.positions.back() + 1 == j;
            m.score += letter_score(typed, i, label, j) + (run ? consecutive : 0);
            m.positions.push_back(j);
        }
    }
    return m;
}

// best[i][j]: the best score with typed[i] on label[j], and from[i][j]: where typed[i-1] was.
// The buffers are reused between calls (a rank over 30k paths would allocate 60k vectors), so a
// Table is valid until the next one is made on the same thread. `from` is only filled when
// `with_path`: a score alone needs no backtracking.
struct Table {
    std::size_t cols;
    std::vector<int>& best;
    std::vector<int>& from;
    bool with_path;
    Table(std::size_t rows, std::size_t cols, bool with_path)
        : cols(cols), best(buffer(0)), from(buffer(1)), with_path(with_path) {
        best.assign(rows * cols, none);
        if (with_path) from.assign(rows * cols, -1);
    }
    int& score(std::size_t i, std::size_t j) { return best[i * cols + j]; }
    int& prev(std::size_t i, std::size_t j) { return from[i * cols + j]; }
    static std::vector<int>& buffer(int which) {
        thread_local std::vector<int> buffers[2];
        return buffers[which];
    }
};

void fill_row(Table& t, std::string_view typed, std::string_view label, std::size_t i) {
    int far_best = none, far_at = -1;   // best of the previous row over columns < j - 1
    for (std::size_t j = 0; j < label.size(); ++j) {
        if (i > 0 && j >= 2 && t.score(i - 1, j - 2) > far_best) {
            far_best = t.score(i - 1, j - 2);
            far_at = static_cast<int>(j - 2);
        }
        if (fold(label[j]) != fold(typed[i])) continue;
        const int base = letter_score(typed, i, label, j);
        if (i == 0) { t.score(i, j) = base; continue; }
        const int diagonal = j > 0 && t.score(i - 1, j - 1) != none ? t.score(i - 1, j - 1) + consecutive : none;
        if (diagonal == none && far_best == none) continue;
        const bool take_diagonal = diagonal >= far_best;
        t.score(i, j) = base + (take_diagonal ? diagonal : far_best);
        if (t.with_path) t.prev(i, j) = take_diagonal ? static_cast<int>(j - 1) : far_at;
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

std::size_t best_end(Table& t, std::size_t rows, std::size_t label_size) {
    std::size_t end = 0;
    for (std::size_t j = 0; j < label_size; ++j)
        if (t.score(rows - 1, j) > t.score(rows - 1, end)) end = j;
    return end;
}

FuzzyMatch best_alignment(std::string_view typed, std::string_view label) {
    Table t(typed.size(), label.size(), true);
    for (std::size_t i = 0; i < typed.size(); ++i) fill_row(t, typed, label, i);
    const auto end = best_end(t, typed.size(), label.size());
    return {t.score(typed.size() - 1, end), backtrack(t, typed.size(), end)};
}

int best_score(std::string_view typed, std::string_view label) {
    Table t(typed.size(), label.size(), false);
    for (std::size_t i = 0; i < typed.size(); ++i) fill_row(t, typed, label, i);
    return t.score(typed.size() - 1, best_end(t, typed.size(), label.size()));
}

bool is_subsequence(std::string_view typed, std::string_view label) {
    std::size_t j = 0;
    for (const char c : typed) {
        while (j < label.size() && fold(label[j]) != fold(c)) ++j;
        if (j++ == label.size()) return false;
    }
    return true;
}
} // namespace

bool is_word_at_non_ascii(std::string_view s, std::size_t i) {
    return ui::is_word_character(s.substr(i, core::utf8::next(s, i) - i));
}

bool is_word_before(std::string_view s, std::size_t i) { return is_word_at(s, core::utf8::prev(s, i)); }

bool is_word_start(std::string_view s, std::size_t j) {
    return j > 0 && !core::utf8::is_continuation(s[j]) &&
           (!is_word_before(s, j) || s[j - 1] == '_' || (is_lower(s[j - 1]) && is_upper(s[j])));
}

namespace {
// A multi-byte letter of `typed` must land on the bytes of one letter of the label, in a run.
// simplify: the DP aligns bytes, so a letter's bytes can land on two letters ("_é" in "_àxé": C3 from
// à, A9 from é) and the match is refused although a whole-letter alignment exists; it is rare, and
// the fix is a DP over letters.
bool letters_whole(std::string_view typed, const std::vector<std::size_t>& positions) {
    for (std::size_t i = 1; i < typed.size(); ++i)
        if (is_continuation(typed[i]) && positions[i] != positions[i - 1] + 1) return false;
    return true;
}

std::optional<FuzzyMatch> match(std::string_view typed, std::string_view label) {
    auto found = greedy(typed, label);
    if (found && !typed.empty() && label.size() <= dp_limit) found = best_alignment(typed, label);
    return found;
}

std::optional<FuzzyMatch> match_beyond_ascii(std::string_view typed, std::string_view label) {
    const auto folded = core::fold_case_beyond_ascii(typed);
    auto found = match(folded, core::fold_case_beyond_ascii(label));
    if (found && !letters_whole(folded, found->positions)) return std::nullopt;
    return found;
}
} // namespace

std::optional<FuzzyMatch> fuzzy_match(std::string_view typed, std::string_view label) {
    return core::has_non_ascii(typed) ? match_beyond_ascii(typed, label) : match(typed, label);
}

std::optional<int> fuzzy_score(std::string_view typed, std::string_view label) {
    if (core::has_non_ascii(typed)) {
        const auto m = match_beyond_ascii(typed, label);
        return m ? std::optional<int>(m->score) : std::nullopt;
    }
    if (!is_subsequence(typed, label)) return std::nullopt;
    if (typed.empty() || label.size() > dp_limit) {
        const auto m = greedy(typed, label);
        return m ? std::optional<int>(m->score) : std::nullopt;
    }
    return best_score(typed, label);
}

} // namespace prism::text
