#pragma once

// Sort keys for a shared list, as in "fractional indexing": a string strictly between two other
// keys in bytewise order, so an insert anywhere writes one key and never renumbers its neighbours.
// A key is a fraction in base 62 written with the digits 0-9A-Za-z (ASCII order is digit order);
// it never ends in '0', so there is always room below it. The algorithm is the midpoint of
// https://observablehq.com/@dgreensp/implementing-fractional-indexing (the `fractional-indexing`
// package), without its integer part.
//
// An empty `before` is the list start, an empty `after` the list end. Bounds that are not in order
// (equal keys from two peers' concurrent inserts, or a key a peer wrote by hand) have no key
// strictly between: `before` is returned, and the item id breaks the tie.
//
// simplify: keys are never rebalanced, so a long run of inserts at one gap grows them by about one
// character per log2(62) halvings; upgrade: re-key a run when a key passes 64 characters.

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace prism::crdt {

namespace fractional_detail {

inline constexpr std::string_view digits =
    "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
inline constexpr int base = static_cast<int>(digits.size());

// A character's digit value; anything else (a hand-written key) reads as 0, which keeps the walk
// finite even when the key breaks the rules.
inline int digit(char c) {
    const std::size_t at = digits.find(c);
    return at == std::string_view::npos ? 0 : static_cast<int>(at);
}

// A key strictly between a and b (no b: the end), for a < b with neither ending in '0'.
inline std::string midpoint(std::string_view a, std::optional<std::string_view> b) {
    if (b) {
        std::size_t n = 0;
        while (n < b->size() && (n < a.size() ? a[n] : digits[0]) == (*b)[n]) ++n;
        if (n > 0) {
            const std::string_view rest_a = n < a.size() ? a.substr(n) : std::string_view{};
            return std::string(b->substr(0, n)) + midpoint(rest_a, b->substr(n));
        }
    }
    const int low = a.empty() ? 0 : digit(a.front());
    const int high = b && !b->empty() ? digit(b->front()) : base;
    if (high - low > 1) return std::string(1, digits[static_cast<std::size_t>((low + high) / 2)]);
    // Adjacent digits: b's first digit alone is between when b goes on, else extend a.
    if (b && b->size() > 1) return std::string(1, b->front());
    return std::string(1, digits[static_cast<std::size_t>(low)]) +
           midpoint(a.empty() ? std::string_view{} : a.substr(1), std::nullopt);
}

// Appending and prepending step one digit rather than halving the room to the end: a list built by
// appends grows its keys by one character per ~61 rows, not one per ~6.
inline std::string key_after(std::string_view before) {
    if (before.empty()) return std::string(1, digits[base / 2]);
    const int first = digit(before.front());
    if (first < base - 1) return std::string(1, digits[static_cast<std::size_t>(first + 1)]);
    // Past the top digit, the new one starts at the bottom, so it too lasts ~61 appends.
    if (before.size() == 1) return std::string{digits[base - 1], digits[1]};
    return std::string(1, digits[base - 1]) + key_after(before.substr(1));
}

inline std::string key_before(std::string_view after) {
    const int first = digit(after.front());
    if (first > 1) return std::string(1, digits[static_cast<std::size_t>(first - 1)]);
    // "0" followed by the top digit sorts below anything starting with "1", and ends in no '0'.
    if (first == 1 || after.size() == 1) return std::string{digits[0], digits[base - 1]};
    return std::string(1, digits[0]) + key_before(after.substr(1));
}

} // namespace fractional_detail

inline std::string between(std::string_view before, std::string_view after) {
    if (after.empty()) return fractional_detail::key_after(before);
    if (before.empty()) return fractional_detail::key_before(after);
    if (before >= after) return std::string(before);
    return fractional_detail::midpoint(before, after);
}

} // namespace prism::crdt
