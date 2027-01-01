#include <prism/core/connection.hpp>

#include <mutex>

namespace prism::core {

Connection connected_all(std::vector<Connection> links) {
    auto held = std::make_shared<std::vector<Connection>>(std::move(links));
    return Connection{std::make_shared<std::function<void()>>([held] {
        for (auto& link : *held) link.disconnect();
    })};
}

} // namespace prism::core

namespace prism::core::hub_detail {

struct ReceiverList::State {
    std::mutex mutex;
    uint64_t next_id = 0;
    std::shared_ptr<const Receivers> receivers = std::make_shared<const Receivers>();

    // Copy-on-write: an emit in flight keeps the list it took.
    uint64_t add(std::shared_ptr<const void> callback, bool takes_args) {
        std::lock_guard lock(mutex);
        const uint64_t id = next_id++;
        auto next = std::make_shared<Receivers>(*receivers);
        next->push_back({id, std::move(callback), takes_args});
        receivers = std::move(next);
        return id;
    }

    void remove(uint64_t id) {
        std::lock_guard lock(mutex);
        auto next = std::make_shared<Receivers>();
        next->reserve(receivers->size());
        for (const auto& receiver : *receivers)
            if (receiver.id != id) next->push_back(receiver);
        receivers = std::move(next);
    }
};

ReceiverList::ReceiverList() : state_(std::make_shared<State>()) {}

bool ReceiverList::empty() const {
    const auto list = receivers();
    return !list || list->empty();
}

std::shared_ptr<const Receivers> ReceiverList::receivers() const {
    if (!state_) return nullptr;
    std::lock_guard lock(state_->mutex);
    return state_->receivers;
}

Connection ReceiverList::add(std::shared_ptr<const void> callback, bool takes_args) {
    if (!state_) state_ = std::make_shared<State>();   // a moved-from hub, used again
    const uint64_t id = state_->add(std::move(callback), takes_args);
    return Connection{std::make_shared<std::function<void()>>(
        [weak = std::weak_ptr<State>(state_), id] {
            if (auto state = weak.lock()) state->remove(id);
        })};
}

Connection ReceiverList::connect_any(std::function<void()> callback) {
    return add(std::make_shared<const std::function<void()>>(std::move(callback)), false);
}

} // namespace prism::core::hub_detail
