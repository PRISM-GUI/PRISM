#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/core/mpsc_queue.hpp>
#include <prism/core/pending_flag.hpp>

#include <atomic>
#include <chrono>
#include <thread>

using namespace prism::core;
using namespace std::chrono_literals;

TEST_CASE("only the first raise since the flag was lowered asks for a wake") {
    PendingFlag flag;
    CHECK(flag.raise());
    CHECK_FALSE(flag.raise());
    flag.lower();
    CHECK(flag.raise());
}

// A post landing just as the consumer ends its batch: a store and a compare-exchange in place of
// the two exchanges lost one in 50 000 here (x86), and the app then slept on it until an event.
TEST_CASE("a push that lands as a batch ends is never left behind") {
    mpsc_queue<int> queue;
    PendingFlag flag;
    std::atomic<int> wakes{0}, taken{0};
    std::atomic<bool> stop{false};
    const auto post = [&] {
        queue.push(1);
        if (flag.raise()) wakes.fetch_add(1);
    };
    std::thread consumer([&] {
        while (!stop.load()) {
            if (wakes.load() == 0) {
                std::this_thread::yield();
                continue;
            }
            wakes.fetch_sub(1);
            int batch = 0;
            while (queue.pop()) ++batch;
            taken.fetch_add(batch);
            flag.lower();
            if (!queue.empty() && flag.raise()) wakes.fetch_add(1);
        }
    });

    int sent = 0;
    bool lost = false;
    const auto end = std::chrono::steady_clock::now() + 1500ms;
    while (!lost && std::chrono::steady_clock::now() < end) {
        post();
        post();
        volatile int spin = 0;
        while (spin < sent % 97) spin = spin + 1;
        post();
        sent += 3;
        const auto since = std::chrono::steady_clock::now();
        while (!lost && taken.load() < sent) lost = std::chrono::steady_clock::now() - since > 5s;
    }
    stop = true;
    consumer.join();
    CHECK_FALSE(lost);
}
