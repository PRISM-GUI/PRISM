#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace prism::core {

// [[nodiscard]]: a discarded Connection disconnects at the end of the statement, so the reaction
// it was meant to install never fires. Keep it, or `static_cast<void>(...)` to say you meant it.
class [[nodiscard]] Connection {
public:
    Connection() = default;

    Connection(std::shared_ptr<std::function<void()>> detach)
        : detach_(std::move(detach)) {}

    // Keepalive: optional shared ownership that lives as long as the Connection
    // does. Used by Python Bound* handles to keep their Slot alive even if the
    // Model is freed before the Connection is disconnected (fixes UAF after
    // removal of nanobind keep_alive on Bound* — see Python fix dea637d review).
    explicit Connection(std::shared_ptr<std::function<void()>> detach,
                        std::shared_ptr<void> keepalive)
        : detach_(std::move(detach)), keepalive_(std::move(keepalive)) {}

    ~Connection() { disconnect(); }

    Connection(Connection&& o) noexcept
        : detach_(std::move(o.detach_)), keepalive_(std::move(o.keepalive_)) {}
    Connection& operator=(Connection&& o) noexcept {
        if (this != &o) {
            disconnect();
            detach_ = std::move(o.detach_);
            keepalive_ = std::move(o.keepalive_);
        }
        return *this;
    }

    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;

    void disconnect() {
        if (auto d = std::move(detach_)) {
            if (*d) (*d)();
        }
        keepalive_.reset();
    }

    // Attach additional ownership without replacing detach — cheap extend.
    void keep_alive(std::shared_ptr<void> h) { keepalive_ = std::move(h); }

private:
    std::shared_ptr<std::function<void()>> detach_;
    std::shared_ptr<void> keepalive_;
};

// One Connection for a group of them: disconnecting it disconnects each of `links`.
Connection connected_all(std::vector<Connection> links);

namespace hub_detail {

// The callback sits behind a pointer so copying the list never copies a callback: a copy
// of one wrapping a Python object would change its reference count, maybe without the GIL.
struct Receiver {
    uint64_t id;
    std::shared_ptr<const void> callback;
    bool takes_args;   // a SenderHub's Callback, or a std::function<void()>
};
using Receivers = std::vector<Receiver>;

// The part of a SenderHub that does not depend on what it sends: who is connected. Every value
// type of a model has a hub, so this is compiled once, in libprism (src/core/connection.cpp).
class ReceiverList {
public:
    ReceiverList();

    // Whether nobody listens: what an emit would say need not be worked out.
    [[nodiscard]] bool empty() const;

    // Connects a callback that wants to know that something was sent, not what.
    [[nodiscard]] Connection connect_any(std::function<void()> callback);

protected:
    [[nodiscard]] Connection add(std::shared_ptr<const void> callback, bool takes_args = true);

    // Frozen on every change: taking it copies one pointer and allocates nothing. Null when the
    // hub was moved from.
    [[nodiscard]] std::shared_ptr<const Receivers> receivers() const;

private:
    struct State;
    std::shared_ptr<State> state_;
};

} // namespace hub_detail

// A signal: callbacks connected to it run on emit(). Like a QObject, it may die before the
// Connections it handed out: they share its receiver list only weakly, so a Connection that
// outlives its hub disconnects from nothing. Moving a hub moves that list, and the Connections
// follow it.
template <typename... Args>
class SenderHub : public hub_detail::ReceiverList {
public:
    using Callback = std::function<void(Args...)>;

    SenderHub() = default;
    SenderHub(const SenderHub&) = delete;
    SenderHub& operator=(const SenderHub&) = delete;
    SenderHub(SenderHub&&) noexcept = default;
    SenderHub& operator=(SenderHub&&) noexcept = default;   // ours die: their Connections go inert

    [[nodiscard]] Connection connect(Callback cb) {
        return add(std::make_shared<const Callback>(std::move(cb)));
    }

    // The callbacks run from a frozen list: a disconnect or connect during emit cannot touch the
    // emit in flight (it affects the next one).
    void emit(Args... args) const {
        const auto snapshot = receivers();
        if (!snapshot) return;
        for (const auto& receiver : *snapshot) {
            if (receiver.takes_args) {
                const auto& callback = *static_cast<const Callback*>(receiver.callback.get());
                if (callback) callback(args...);
            } else {
                const auto& callback = *static_cast<const std::function<void()>*>(receiver.callback.get());
                if (callback) callback();
            }
        }
    }
};

// Pipe adaptor: hub | core::then(f) → Connection
template <typename F>
struct Then {
    F fn;
};

template <typename F>
auto then(F&& fn) {
    return Then<std::decay_t<F>>{std::forward<F>(fn)};
}

template <typename... Args, typename F>
[[nodiscard]] Connection operator|(SenderHub<Args...>& hub, Then<F> adaptor) {
    return hub.connect(std::move(adaptor.fn));
}

} // namespace prism::core
