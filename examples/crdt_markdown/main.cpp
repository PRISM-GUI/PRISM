// crdt_markdown: one Markdown source shared by two peers in one window, each its own Doc, joined by
// the real y-protocols sync (crdt::Link). Each peer edits the source and shows a preview rendered
// from it (doc/integrations/crdt.md, "Shared text").
//
// Every source change logs one line, which the wasm shell sends to console.log:
// tests/web/crdt_markdown.mjs types on both sides in a browser and checks the lines agree.
#include <prism/crdt/doc.hpp>
#include <prism/crdt/sync.hpp>
#include <prism/prism.hpp>
#include <prism/text/markdown.hpp>

#include <cstdio>
#include <functional>
#include <string>

using namespace prism;

struct Peer {
    char tag;   // A or B, in the log
    crdt::Doc doc;
    text::Document source;
    text::Document preview;
    core::Wiring wiring;

    explicit Peer(char peer_tag) : tag(peer_tag) {
        doc.bind_text("markdown", source);
        wiring.on(source, [this](const text::Change&) {
            const std::string markdown = source.text();
            preview.assign(text::markdown(markdown));
            // Size and hash of the whole source: what the browser test compares between peers.
            std::printf("md %c %zu %016zx\n", tag, markdown.size(), std::hash<std::string>{}(markdown));
            std::fflush(stdout);
        });
    }

    void view(app::ViewBuilder& vb) {
        vb.vstack([&] {
            vb.text_editor(source, {.view = {.family = render::FontRole::Mono}});
            vb.text_view(preview);
        });
    }
};

struct Twins {
    Peer a{'A'};
    Peer b{'B'};
    crdt::Link link{a.doc, b.doc};

    void attach(app::AppContext&) {
        // A local edit after binding, so it reaches B through the sync like any typing.
        a.source.insert(a.source.end(), "# Shared Markdown\n\nType on either side: the other follows.\n\n"
                                        "- each peer renders its own **preview**\n");
        std::printf("md ready\n");
        std::fflush(stdout);
    }

    void view(app::ViewBuilder& vb) {
        vb.hstack([&] {
            a.view(vb);
            vb.gap(24.f);
            b.view(vb);
        });
    }
};

int main() {
    Twins twins;
    return app::run(twins, {.title = "Markdown twins", .width = 1200, .height = 700});
}
