#pragma once
// prism.fuzzy_rank: candidates ranked against typed letters (text/fuzzy.hpp). Strings are
// converted once, then ranking runs without the GIL.

#include "common.hpp"

#include <prism/text/fuzzy.hpp>

#include <algorithm>
#include <numeric>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace fuzzy_rank_detail {

struct Scored {
    std::size_t index;
    int score;
};

// The index of the code point holding a UTF-8 byte: lead bytes up to and including it, minus one.
inline std::size_t code_point_index(const std::string& s, std::size_t byte) {
    return static_cast<std::size_t>(std::count_if(s.begin(), s.begin() + static_cast<std::ptrdiff_t>(byte) + 1,
                                                  [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; })) - 1;
}

inline std::vector<Scored> best_first(const std::vector<std::string>& labels, const std::string& query, std::size_t limit) {
    std::vector<Scored> kept;
    for (std::size_t i = 0; i < labels.size(); ++i)
        if (auto score = prism::text::fuzzy_score(query, labels[i])) kept.push_back({i, *score});
    const auto before = [&](const Scored& a, const Scored& b) {
        if (a.score != b.score) return a.score > b.score;
        if (labels[a.index].size() != labels[b.index].size()) return labels[a.index].size() < labels[b.index].size();
        return a.index < b.index;
    };
    const auto top = std::min(limit, kept.size());
    std::partial_sort(kept.begin(), kept.begin() + static_cast<std::ptrdiff_t>(top), kept.end(), before);
    kept.resize(top);
    return kept;
}

inline std::vector<Scored> in_order(std::size_t n, std::size_t limit) {
    std::vector<Scored> all(std::min(n, limit));
    for (std::size_t i = 0; i < all.size(); ++i) all[i] = {i, 0};
    return all;
}

inline std::vector<std::size_t> positions_of(const std::string& query, const std::string& label) {
    const auto match = prism::text::fuzzy_match(query, label);
    std::vector<std::size_t> out;
    if (match)
        for (auto byte : match->positions) {
            const auto index = code_point_index(label, byte);
            if (out.empty() || out.back() != index) out.push_back(index);
        }
    return out;
}

// surrogatepass, not surrogateescape: a lone surrogate (os.listdir on a non-UTF-8 name) becomes a
// 3-byte sequence, so one lead byte still means one code point and the positions stay indices.
inline std::string utf8_of(nb::handle text) {
    if (!PyUnicode_Check(text.ptr())) return nb::cast<std::string>(text);
    PyObject* bytes = PyUnicode_AsEncodedString(text.ptr(), "utf-8", "surrogatepass");
    if (!bytes) throw nb::python_error();
    nb::object owned = nb::steal(bytes);
    return std::string(PyBytes_AsString(bytes), static_cast<std::size_t>(PyBytes_Size(bytes)));
}

inline std::string label_of(nb::handle candidate, const nb::object& key) {
    nb::object text = key.is_none() ? nb::borrow(candidate) : key(candidate);
    return utf8_of(text);
}

} // namespace fuzzy_rank_detail

inline nb::list fuzzy_rank(nb::iterable candidates, nb::object query_text, std::optional<std::size_t> limit, nb::object key) {
    namespace d = fuzzy_rank_detail;
    const std::string query = d::utf8_of(query_text);
    nb::list objects;
    std::vector<std::string> labels;
    for (nb::handle c : candidates) {
        objects.append(nb::borrow(c));
        labels.push_back(d::label_of(c, key));
    }
    const auto cap = limit.value_or(labels.size());
    std::vector<d::Scored> ranked;
    std::vector<std::vector<std::size_t>> positions;
    {
        nb::gil_scoped_release release;
        ranked = query.empty() ? d::in_order(labels.size(), cap) : d::best_first(labels, query, cap);
        for (const auto& r : ranked)
            positions.push_back(query.empty() ? std::vector<std::size_t>{} : d::positions_of(query, labels[r.index]));
    }
    nb::list out;
    for (std::size_t i = 0; i < ranked.size(); ++i)
        out.append(nb::make_tuple(objects[ranked[i].index], nb::cast(positions[i])));
    return out;
}
