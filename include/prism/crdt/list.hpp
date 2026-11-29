#pragma once

// crdt::List<T>: a core::List<T> marked for the shared flavor, as crdt::Field is a core::Field.
// Doc::bind_list(key, list) takes it, and bind(doc, model) walks it like a field: a list member of
// a model struct travels under its member name, dotted under a nested struct. The list adds no
// state and no member; its own hubs (on_insert, on_remove, on_update, on_move) say what changed. A
// bound list stays at its address while bound, as a bound field does, and an item is either a
// shared scalar or a struct whose crdt::Field members travel per field.

#include <prism/core/list.hpp>
#include <prism/crdt/field.hpp>

#include <type_traits>

#if __cpp_impl_reflection
#include <meta>
#endif

namespace prism::crdt {

template <typename T>
struct List : core::List<T> {
    using core::List<T>::List;
};

template <typename T>
struct is_crdt_list : std::false_type {};

template <typename T>
struct is_crdt_list<List<T>> : std::true_type {};

template <typename T>
inline constexpr bool is_crdt_list_v = is_crdt_list<T>::value;

#if __cpp_impl_reflection

// What the shared code asks of a struct's members, by reflection: a struct item travels as its
// crdt::Field members (has_crdt_fields), and bind() walks a struct that holds either a field or a
// list (has_crdt_members). A core::Field or core::List is not ours, and a plain value neither.
namespace reflect_detail {

template <typename T>
consteval bool has_crdt_fields() {
    if constexpr (!std::is_class_v<T>) return false;
    else {
        static constexpr auto members = std::define_static_array(
            std::meta::nonstatic_data_members_of(^^T, std::meta::access_context::unchecked()));
        bool found = false;
        template for (constexpr auto m : members) {
            using M = std::remove_cvref_t<typename[:std::meta::type_of(m):]>;
            if constexpr (is_crdt_field_v<M>) found = true;
            else if constexpr (std::is_class_v<M> && has_crdt_fields<M>()) found = true;
        }
        return found;
    }
}

template <typename T>
consteval bool has_crdt_members() {
    if constexpr (!std::is_class_v<T>) return false;
    else {
        static constexpr auto members = std::define_static_array(
            std::meta::nonstatic_data_members_of(^^T, std::meta::access_context::unchecked()));
        bool found = false;
        template for (constexpr auto m : members) {
            using M = std::remove_cvref_t<typename[:std::meta::type_of(m):]>;
            if constexpr (is_crdt_field_v<M> || is_crdt_list_v<M>) found = true;
            else if constexpr (std::is_class_v<M> && has_crdt_members<M>()) found = true;
        }
        return found;
    }
}

} // namespace reflect_detail

#endif // __cpp_impl_reflection

} // namespace prism::crdt
