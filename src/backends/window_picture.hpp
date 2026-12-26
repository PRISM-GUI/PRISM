#pragma once

#include <SDL3/SDL.h>

#include <chrono>
#include <memory>
#include <optional>
#include <string>

namespace prism::backends {

// PRISM_SCREENSHOT=file.png: the app opens no window on the screen, writes the picture of its main
// one there once it is still, and ends. For documentation, a CI, or an editor that shows it.
class WindowPicture {
public:
    using clock = std::chrono::steady_clock;

    static constexpr std::chrono::milliseconds still{300};    // no new frame for that long
    static constexpr std::chrono::milliseconds longest{5000}; // of an app that never is

    WindowPicture(std::string file, clock::time_point now) : file_(std::move(file)), started_(now) {}

    static std::unique_ptr<WindowPicture> asked(const char* file);   // the variable's value

    void presented(clock::time_point now) { last_frame_ = now; }
    bool due(clock::time_point now) const { return left(now).count() == 0; }
    std::chrono::milliseconds left(clock::time_point now) const;   // rounded up

    // What the renderer has drawn and not presented yet. Says on stderr why it cannot.
    bool save(SDL_Renderer* renderer) const;

private:
    std::string file_;
    clock::time_point started_;
    std::optional<clock::time_point> last_frame_;
};

} // namespace prism::backends
