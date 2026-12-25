#pragma once

#include <atomic>
#include <thread>

namespace prism::core {

// The thread that owns the app's model while an app runs (model_app's logic thread); none
// otherwise. Other threads hand their changes over (AppContext::post, Shared<T>, Channel<T>).
// Defined once, in libprism (src/core/shared_state.cpp): an inline variable gets one copy per
// shared object that hides its symbols (a Python extension does), and the copies disagree.
extern std::atomic<std::thread::id> logic_thread;

// True on a thread that changes fields no app shows (its own copy of something), or that acts while the
// logic thread waits for it: its changes are let through. Per thread.
bool& model_lent();

// Whether this thread may change the model now: no app runs, or this is its logic thread.
inline bool may_change_model() {
    auto owner = logic_thread.load(std::memory_order_acquire);
    return owner == std::thread::id{} || owner == std::this_thread::get_id() || model_lent();
}

// A model change from a thread that may not make one. Always on, not only under assert: a
// release build (NDEBUG) would race silently. Reports the violation on stderr and aborts.
// Defined once, in libprism (src/core/shared_state.cpp), so the message lives in one place.
[[noreturn]] void model_thread_violation();

} // namespace prism::core
