#pragma once

#include <type_traits>

// Marks a type whose type_info must be one shared copy in the whole process.
//
// WidgetNode::edit_state is a std::any, and the types stored in it travel between libprism and
// code compiled into a client, such as the Python extension. That client is built with hidden
// symbols, so its copy of a stored type's type_info would be private to it. libc++ compares
// type_info by address (libstdc++ compares names), so std::any_cast would then miss state
// libprism wrote, and the hidden client's state would be invisible to libprism -- a null read
// on the first drag of a dock tab. Default visibility keeps a single coalesced type_info, and
// for a class template such as std::shared_ptr<T> the specialization follows its argument's
// visibility, so annotating T covers the shared_ptr<T> states too.
//
// DragRole values are std::any too, but every drag type's source and consumer live on the same
// side today (both in libprism, or both in a header only the client compiles), so they need the
// same annotation only once a drag value starts crossing.
#if defined(_MSC_VER)
#  define PRISM_SHARED_TYPE
#elif defined(__clang__) && __has_attribute(type_visibility)
#  define PRISM_SHARED_TYPE __attribute__((visibility("default"), type_visibility("default")))
#elif defined(__GNUC__)
// Older clangs (Apple's, before LLVM 17) have no type_visibility; plain default visibility still
// gives a class's type_info default visibility.
#  define PRISM_SHARED_TYPE __attribute__((visibility("default")))
#else
#  define PRISM_SHARED_TYPE
#endif

// The marker PRISM_SHARED_TYPE_TAG puts in a marked type's body, where the edit-state entry
// points check for it: forgetting the tag is then a compile error instead of a macOS-only crash.
#define PRISM_SHARED_TYPE_TAG using prism_shared_type = void;

namespace prism::core {

// Whether T is a type whose stored state is tagged, or a smart pointer to one (the shared_ptr<T>
// states: std::shared_ptr<TabBarEditState> and the like).
template <typename T>
constexpr bool shared_type_tagged() {
    using U = std::remove_cvref_t<T>;
    if constexpr (requires { typename U::prism_shared_type; }) return true;
    else if constexpr (requires { typename U::element_type; }) return shared_type_tagged<typename U::element_type>();
    else return false;
}

} // namespace prism::core

