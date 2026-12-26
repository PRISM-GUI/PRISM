#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/backends/queued_clipboard.hpp>

#include <atomic>
#include <string>
#include <thread>
#include <vector>

TEST_CASE("texts set from any thread are applied in order on drain, with one wake each") {
    std::atomic<int> wakes{0};
    prism::backends::QueuedClipboard cb{[&] { ++wakes; }};
    std::thread([&] { cb.set_text("a"); cb.set_text("b"); }).join();
    CHECK(wakes == 2);
    std::vector<std::string> applied;
    cb.drain([&](const std::string& s) { applied.push_back(s); });
    CHECK(applied == std::vector<std::string>{"a", "b"});
    cb.drain([&](const std::string& s) { applied.push_back(s); });
    CHECK(applied.size() == 2);   // drained once
}

TEST_CASE("paste requests made from any thread are drained in order, one wake each") {
    std::atomic<int> wakes{0};
    prism::backends::QueuedClipboard cb{[&] { ++wakes; }};
    std::thread([&] { cb.request_paste(3); cb.request_paste(5); }).join();
    CHECK(wakes == 2);
    std::vector<std::uint32_t> asked;
    cb.drain_paste_requests([&](std::uint32_t w) { asked.push_back(w); });
    CHECK(asked == std::vector<std::uint32_t>{3, 5});
}

TEST_CASE("those who ask for the text get it on drain, read once for all, and not at all when none asks") {
    std::atomic<int> wakes{0};
    prism::backends::QueuedClipboard cb{[&] { ++wakes; }};
    int reads = 0;
    auto read = [&] { ++reads; return std::string{"held"}; };
    cb.drain_text_requests(read);
    CHECK(reads == 0);
    std::vector<std::string> told;
    std::thread([&] { for (int i = 0; i < 2; ++i) cb.request_text([&](std::string s) { told.push_back(s); }); }).join();
    CHECK(wakes == 2);
    CHECK(told.empty());
    cb.drain_text_requests(read);
    CHECK(told == std::vector<std::string>{"held", "held"});
    CHECK(reads == 1);
}
