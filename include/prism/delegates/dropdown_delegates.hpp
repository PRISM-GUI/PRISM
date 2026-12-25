#pragma once

#include <prism/ui/delegate.hpp>

#include <cstddef>
#include <functional>
#include <string>

namespace prism::ui {

namespace dropdown_detail {

struct DropdownLabelResolver {
    std::function<std::string(size_t)> label_at;
    size_t count;
};

constexpr Width dd_padding{8.f}; // used only as a horizontal inset below
constexpr float dd_font_size = 14.f;
constexpr Height dd_option_h{28.f};

// Defined in src/delegates/dropdown_delegates.cpp.

// The open list of a dropdown: its box, one dd_option_h row per option from the box's top, the
// highlighted one filled. Also the list a table's choice cell opens.
void draw_option_list(DrawList& dl, Rect box, const DropdownLabelResolver& resolver, size_t highlighted,
                      const Theme& t);

// The width that shows the longest option whole: at least a field's usual one, at most twice it.
float dropdown_width(const WidgetNode& node, const DropdownLabelResolver& resolver);

void dropdown_record(DrawList& dl, WidgetNode& node,
                     const std::string& current_label,
                     const DropdownLabelResolver& resolver);

bool dropdown_handle_input(const InputEvent& ev, WidgetNode& node,
                           size_t current_index, size_t count,
                           std::function<void(size_t)> select);

} // namespace dropdown_detail

// --- Widget<ScopedEnum T> method bodies ---

template <ScopedEnum T>
    requires (!TextEditable<T>)
float Widget<T>::intrinsic_width(const Field<T>&, const WidgetNode& node) {
    return dropdown_detail::dropdown_width(node, {[](size_t i) { return std::string(enum_label<T>(i)); }, enum_count<T>()});
}

template <ScopedEnum T>
    requires (!TextEditable<T>)
void Widget<T>::record(DrawList& dl, const Field<T>& field, WidgetNode& node) {
    size_t idx = enum_index(field.get());
    std::string label = enum_label<T>(idx);
    dropdown_detail::DropdownLabelResolver resolver{
        .label_at = [](size_t i) { return enum_label<T>(i); },
        .count = enum_count<T>()
    };
    dropdown_detail::dropdown_record(dl, node, label, resolver);
}

template <ScopedEnum T>
    requires (!TextEditable<T>)
void Widget<T>::handle_input(Field<T>& field, const InputEvent& ev, WidgetNode& node) {
    size_t current = enum_index(field.get());
    constexpr size_t count = enum_count<T>();
    dropdown_detail::dropdown_handle_input(ev, node, current, count,
        [&](size_t idx) { field.set(enum_from_index<T>(idx)); });
}

// --- Widget<Dropdown<T>> method bodies ---

namespace dropdown_detail {
template <ScopedEnum T>
DropdownLabelResolver labels_of(const Dropdown<T>& dd) {
    return {.label_at = [&dd](size_t i) -> std::string { return dd.labels.empty() ? enum_label<T>(i) : dd.labels[i]; },
            .count = enum_count<T>()};
}
} // namespace dropdown_detail

template <ScopedEnum T>
float Widget<Dropdown<T>>::intrinsic_width(const Field<Dropdown<T>>& field, const WidgetNode& node) {
    return dropdown_detail::dropdown_width(node, dropdown_detail::labels_of(field.get()));
}

template <ScopedEnum T>
void Widget<Dropdown<T>>::record(DrawList& dl, const Field<Dropdown<T>>& field,
                                    WidgetNode& node) {
    const auto resolver = dropdown_detail::labels_of(field.get());
    dropdown_detail::dropdown_record(dl, node, resolver.label_at(enum_index(field.get().value)), resolver);
}

template <ScopedEnum T>
void Widget<Dropdown<T>>::handle_input(Field<Dropdown<T>>& field, const InputEvent& ev,
                                          WidgetNode& node) {
    auto dd = field.get();
    size_t current = enum_index(dd.value);
    constexpr size_t count = enum_count<T>();
    dropdown_detail::dropdown_handle_input(ev, node, current, count,
        [&](size_t idx) {
            dd.value = enum_from_index<T>(idx);
            field.set(dd);
        });
}

} // namespace prism::ui
