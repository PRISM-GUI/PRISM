#pragma once

// bind(doc, model): every crdt::Field and crdt::List of a model struct, bound to the key of its
// member name. A nested struct that holds crdt fields or lists contributes a dotted prefix, so its
// members keep the shape of the model in the document; a core::Field or core::List is left alone
// and stays local to this replica.
//
//   namespace model = prism::crdt;
//   struct Gain { model::Field<double> gain; model::List<int> tags; core::Field<int> previews; };
//   model::Doc doc;
//   model::bind(doc, gain);            // "gain" and "tags" travel, "previews" does not
//
// Reflection only: without it, bind the fields and lists by hand, which is what the rest of core
// does too.

#include <prism/crdt/doc.hpp>
#include <prism/crdt/field.hpp>
#include <prism/crdt/list.hpp>

#include <string_view>
#include <type_traits>

#if __cpp_impl_reflection
#include <meta>
#endif

#if __cpp_impl_reflection

namespace prism::crdt {

// The walk itself, over anything that takes bind(key, field), bind_list(key, list) and map(name):
// a Doc, or one of its nested maps.
template <typename Target, typename Model>
void bind_each(Target& target, Model& model) {
    static constexpr auto members = std::define_static_array(
        std::meta::nonstatic_data_members_of(^^Model, std::meta::access_context::unchecked()));
    template for (constexpr auto m : members) {
        auto& member = model.[:m:];
        using M = std::remove_cvref_t<decltype(member)>;
        const std::string_view name = std::meta::identifier_of(m);
        if constexpr (is_crdt_field_v<M>) {
            target.bind(name, member);
        } else if constexpr (is_crdt_list_v<M>) {
            target.bind_list(name, member);
        } else if constexpr (std::is_class_v<M> && reflect_detail::has_crdt_members<M>()) {
            auto nested = target.map(name);
            bind_each(nested, member);
        }
    }
}

template <typename Model>
void bind(Doc& doc, Model& model) {
    bind_each(doc, model);
}

} // namespace prism::crdt

#endif // __cpp_impl_reflection
