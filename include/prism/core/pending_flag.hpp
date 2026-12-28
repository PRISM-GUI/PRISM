#pragma once

#include <atomic>

namespace prism::core {

// Says that a queue has something its consumer has not been told about yet. A producer pushes,
// then raises it, and wakes the consumer when raise() answers true. The consumer takes everything,
// lowers it, then looks at the queue once more. Any push is then either seen by that look or wakes.
//
// Both sides exchange, whatever the flag held: lower() then reads the last raise(), which makes
// that producer's push visible to the look. With a plain store, or a compare-exchange that fails,
// the look can miss a push whose producer still saw the flag up, and nobody wakes.
class PendingFlag {
    std::atomic<bool> up_{false};

public:
    [[nodiscard]] bool raise() { return !up_.exchange(true, std::memory_order_acq_rel); }
    bool lower() { return up_.exchange(false, std::memory_order_acq_rel); }
};

} // namespace prism::core
