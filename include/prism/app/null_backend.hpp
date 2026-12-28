#pragma once

#include <prism/app/headless_window.hpp>

namespace prism::app {

class NullBackend final : public HeadlessBackend {
public:
    void submit(WindowId, std::shared_ptr<const SceneSnapshot>) override {}
};

} // namespace prism::app
