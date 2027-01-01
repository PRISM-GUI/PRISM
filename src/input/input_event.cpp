#include <prism/input/input_event.hpp>

#include <variant>

namespace prism::input {

InputEvent localize_mouse(const InputEvent& ev, const Placed& at) {
    return std::visit([&](auto e) -> InputEvent {
        if constexpr (requires { e.position; }) e.position = at.to_local(e.position);
        return e;
    }, ev);
}

} // namespace prism::input
