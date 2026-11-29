#pragma once

#include <prism/core/connection.hpp>

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <ranges>
#include <vector>

namespace prism::core {

template <typename T>
class List {
public:
    using value_type = T;
    void push_back(T item) {
        items_.push_back(std::move(item));
        inserted_.emit(items_.size() - 1, items_.back());
    }

    // Puts `item` at `index` (size() appends); what was there and after moves down one.
    void insert(size_t index, T item) {
        auto at = items_.insert(items_.begin() + static_cast<ptrdiff_t>(index), std::move(item));
        inserted_.emit(index, *at);
    }

    // Removes every item, last first, each with its on_remove().
    void clear() {
        while (!items_.empty()) erase(items_.size() - 1);
    }

    void erase(size_t index) {
        items_.erase(items_.begin() + static_cast<ptrdiff_t>(index));
        removed_.emit(index);
    }

    // Takes the item at `from` out and puts it back at `to` (an index in the list as it is after
    // the move). Reported as updates of the slots that changed, so views redraw them in place,
    // then as a move, for whoever tracks items by index (a selection).
    void move(size_t from, size_t to) {
        if (from == to || from >= items_.size() || to >= items_.size()) return;
        auto first = items_.begin() + static_cast<ptrdiff_t>(std::min(from, to));
        auto last = items_.begin() + static_cast<ptrdiff_t>(std::max(from, to)) + 1;
        if (from < to) std::rotate(first, first + 1, last);
        else std::rotate(first, last - 1, last);
        moving_ = true;
        for (size_t i = std::min(from, to); i <= std::max(from, to); ++i) updated_.emit(i, items_[i]);
        moving_ = false;
        moved_.emit(from, to);
    }

    void set(size_t index, T value) {
        items_[index] = std::move(value);
        updated_.emit(index, items_[index]);
    }

    // The list becomes `new_values`: rows past its end are removed or added, and the ones in
    // both are updated -- only those that changed, so views keep the widgets of the others.
    void replace_all(std::ranges::range auto&& new_values) {
        size_t n = std::ranges::size(new_values);
        while (items_.size() > n) erase(items_.size() - 1);
        size_t i = 0;
        for (auto&& v : new_values) {
            if (i >= items_.size()) push_back(std::forward<decltype(v)>(v));
            else if (!same(items_[i], v)) set(i, std::forward<decltype(v)>(v));
            ++i;
        }
    }

    [[nodiscard]] const T& operator[](size_t i) const { return items_[i]; }
    [[nodiscard]] size_t size() const { return items_.size(); }
    [[nodiscard]] bool empty() const { return items_.empty(); }

    // True only while move() reports the slots it shifted. Those updates show rows that changed
    // place, not content, and a listener that writes whole rows (the shared list binding, which
    // keys a row by its place) must not take them for edits: the move that follows says the one
    // slot whose row really moved.
    [[nodiscard]] bool moving() const { return moving_; }

    auto begin() const { return items_.begin(); }
    auto end() const { return items_.end(); }

    SenderHub<size_t, const T&>& on_insert() { return inserted_; }
    SenderHub<size_t>& on_remove() { return removed_; }
    SenderHub<size_t, const T&>& on_update() { return updated_; }
    SenderHub<size_t, size_t>& on_move() { return moved_; }   // (from, to), as move() takes them

private:
    static bool same(const T& a, const auto& b) {
        if constexpr (std::equality_comparable_with<T, decltype(b)>) return a == b;
        else return false;
    }

    std::vector<T> items_;
    bool moving_ = false;
    SenderHub<size_t, const T&> inserted_;
    SenderHub<size_t> removed_;
    SenderHub<size_t, const T&> updated_;
    SenderHub<size_t, size_t> moved_;
};

// Where the item at `index` is after move(from, to).
inline size_t index_after_move(size_t index, size_t from, size_t to) {
    if (index == from) return to;
    if (from < index && index <= to) return index - 1;
    if (to <= index && index < from) return index + 1;
    return index;
}

// The same three questions for a set of indices ascending, as a table's selected rows are: the
// list inserted `at`, removed `gone`, or moved a row from `from` to `to`.
inline std::vector<size_t> indices_after_insert(std::vector<size_t> indices, size_t at) {
    for (auto& index : indices)
        if (index >= at) ++index;
    return indices;
}

inline std::vector<size_t> indices_after_remove(std::vector<size_t> indices, size_t gone) {
    std::erase_if(indices, [gone](size_t index) { return index == gone; });
    for (auto& index : indices)
        if (index > gone) --index;
    return indices;
}

// Ascending again afterwards: the moved row can pass the others.
inline std::vector<size_t> indices_after_move(std::vector<size_t> indices, size_t from, size_t to) {
    for (auto& index : indices) index = index_after_move(index, from, to);
    std::ranges::sort(indices);
    return indices;
}

} // namespace prism::core
