#pragma once
// Python data as C++ columns for plots: numpy arrays (copied whole) and any other sequence, checked
// on the calling thread so that a mistake raises where it was made.

#include "common.hpp"
#include <nanobind/ndarray.h>
#include <cmath>
#include <fmt/format.h>
#include <fmt/ranges.h>
#include <string>
#include <string_view>
#include <vector>

namespace prism_py {

[[noreturn]] inline void raise_value(const std::string& text) { throw nb::value_error(text.c_str()); }
[[noreturn]] inline void raise_type(const std::string& text) { throw nb::type_error(text.c_str()); }

inline bool is_text(nb::handle h) { return nb::isinstance<nb::str>(h) || nb::isinstance<nb::bytes>(h); }
inline bool is_list_or_tuple(nb::handle h) { return nb::isinstance<nb::list>(h) || nb::isinstance<nb::tuple>(h); }

// The items of a list, a tuple or any other iterable; text is refused (it would come apart in letters).
inline std::vector<nb::object> items_of(nb::handle h, std::string_view what) {
    if (is_text(h) || !nb::hasattr(h, "__iter__")) raise_type(fmt::format("{} must be a list, a tuple or an array", what));
    std::vector<nb::object> out;
    for (nb::handle item : nb::iter(h)) out.push_back(nb::borrow(item));
    return out;
}

template <typename T, std::size_t Dims>
using Array = nb::ndarray<const T, nb::ndim<Dims>, nb::c_contig, nb::device::cpu>;

template <typename T>
std::vector<T> numbers_of(nb::handle h, std::string_view what) {
    if (Array<T, 1> a; !is_list_or_tuple(h) && nb::try_cast(h, a)) return {a.data(), a.data() + a.size()};
    std::vector<T> out;
    for (const nb::object& item : items_of(h, what)) {
        T value{};
        if (is_text(item) || !nb::try_cast(item, value))
            raise_type(fmt::format("{}[{}] is not a number", what, out.size()));
        out.push_back(value);
    }
    return out;
}

inline std::string text_of(nb::handle h, std::string_view what) {
    if (!nb::isinstance<nb::str>(h)) raise_type(fmt::format("{} must be a str", what));
    return nb::cast<std::string>(h);
}

inline std::vector<std::string> texts_of(nb::handle h, std::string_view what) {
    std::vector<std::string> out;
    for (const nb::object& item : items_of(h, what)) {
        if (!nb::isinstance<nb::str>(item)) raise_type(fmt::format("{}[{}] must be a str", what, out.size()));
        out.push_back(nb::cast<std::string>(item));
    }
    return out;
}

inline void check_same_length(std::string_view a, std::size_t na, std::string_view b, std::size_t nb_) {
    if (na != nb_) raise_value(fmt::format("{} has {} values and {} has {}", a, na, b, nb_));
}

inline void check_finite(const std::vector<double>& values, std::string_view what) {
    for (std::size_t i = 0; i < values.size(); ++i)
        if (!std::isfinite(values[i])) raise_value(fmt::format("{}[{}] is not finite", what, i));
}

// Rows of equal length, one after the other.
struct Table {
    std::vector<float> values;
    std::size_t rows = 0;
    std::size_t columns = 0;
};

inline Table table_of(nb::handle h, std::string_view what) {
    if (Array<float, 2> a; !is_list_or_tuple(h) && nb::try_cast(h, a))
        return {{a.data(), a.data() + a.size()}, a.shape(0), a.shape(1)};
    Table out;
    for (const nb::object& item : items_of(h, what)) {
        const auto row = numbers_of<float>(item, fmt::format("{}[{}]", what, out.rows));
        if (out.rows == 0) out.columns = row.size();
        if (row.size() != out.columns)
            raise_value(fmt::format("{}[{}] has {} values, the rows before it {}", what, out.rows, row.size(), out.columns));
        out.values.insert(out.values.end(), row.begin(), row.end());
        ++out.rows;
    }
    return out;
}

// Exactly '#rrggbb', checked here so that a typo raises at the call site instead of on the logic
// thread, where only on_error would see it.
inline Color hex_color(const std::string& s) {
    const bool ok = s.size() == 7 && s[0] == '#' && s.find_first_not_of("0123456789abcdefABCDEF", 1) == std::string::npos;
    if (!ok) raise_value("plot color must be '#rrggbb', got '" + s + "'");
    const auto hex = [&s](std::size_t at) { return static_cast<std::uint8_t>(std::stoi(s.substr(at, 2), nullptr, 16)); };
    return Color::rgba(hex(1), hex(3), hex(5));
}

// The value `name` stands for in `choices` ({{"max", Reduce::Max}, ...}).
template <typename T, std::size_t N>
T choice_of(const std::string& name, const char* what, const std::pair<const char*, T> (&choices)[N]) {
    std::string known;
    for (const auto& [text, value] : choices) {
        if (name == text) return value;
        known += (known.empty() ? "'" : ", '") + std::string(text) + "'";
    }
    raise_value(fmt::format("{} must be one of {}, got '{}'", what, known, name));
}

}  // namespace prism_py
