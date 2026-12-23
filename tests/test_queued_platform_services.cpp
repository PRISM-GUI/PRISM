#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/backends/queued_platform_services.hpp>

#include <thread>

using namespace prism::app;
using prism::backends::QueuedPlatformServices;

TEST_CASE("requests from any thread queue up, wake the owning thread, and drain in order") {
    int wakes = 0;
    QueuedPlatformServices q{[&] { ++wakes; }};
    std::thread t([&] {
        q.show_file_dialog(7, {.kind = FileDialogKind::Save, .title = "Save", .filters = {}, .start = {}},
                           [](FileDialogResult) {});
    });
    t.join();
    q.show_message(7, MessageKind::Warning, "Careful", "text");
    q.set_menu_bar(7, {{.id = 3, .title = "File", .items = {}}});
    q.request_attention(7);
    CHECK(wakes == 4);
    std::vector<std::string> seen;
    q.drain([&](QueuedPlatformServices::FileRequest& f) { seen.push_back("file:" + f.dialog.title); },
            [&](QueuedPlatformServices::MessageRequest& m) { seen.push_back("message:" + m.title); },
            [&](QueuedPlatformServices::MenuBarRequest& b) { seen.push_back("menus:" + b.menus.front().title); },
            [&](QueuedPlatformServices::AttentionRequest& a) { seen.push_back("attention:" + std::to_string(a.window)); });
    CHECK(seen == std::vector<std::string>{"file:Save", "message:Careful", "menus:File", "attention:7"});
    std::size_t again = 0;
    q.drain([&](auto&) { ++again; }, [&](auto&) { ++again; }, [&](auto&) { ++again; }, [&](auto&) { ++again; });
    CHECK(q.in_front());
    q.set_in_front(false);
    CHECK_FALSE(q.in_front());
    CHECK(again == 0);
}
