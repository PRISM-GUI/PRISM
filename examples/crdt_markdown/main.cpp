// crdt_markdown: one Markdown source shared by two peers in one window, each its own Doc, joined by
// the real y-protocols sync (crdt::Link). Each peer edits the source, shows a preview rendered from
// it, and draws the other's caret (doc/integrations/crdt.md, "Shared text" and "Presence").
//
// Every source change logs one line, which the wasm shell sends to console.log:
// tests/web/crdt_markdown.mjs types on both sides in a browser and checks the lines agree. Every
// change of the peers it sees logs `peers <A|B> <count> <name>@<block>:<byte>...`, which the same
// test reads after typing on the other side.
#include <prism/crdt/doc.hpp>
#include <prism/crdt/presence.hpp>
#include <prism/crdt/sync.hpp>
#include <prism/prism.hpp>
#include <prism/text/markdown.hpp>

#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace prism;

struct Peer {
    char tag;   // A or B, in the log
    crdt::Doc doc;
    text::Document source;
    text::Document preview;
    std::unique_ptr<crdt::Presence> presence;   // after bind_text: edits reach its marks in order
    core::Wiring wiring;

    Peer(char peer_tag, crdt::User user) : tag(peer_tag) {
        doc.bind_text("markdown", source);
        presence = std::make_unique<crdt::Presence>(doc, "markdown", source, std::move(user));
        wiring.on(source, [this](const text::Change&) {
            const std::string markdown = source.text();
            preview.assign(text::markdown(markdown));
            // Size and hash of the whole source: what the browser test compares between peers.
            std::printf("md %c %zu %016zx\n", tag, markdown.size(), std::hash<std::string>{}(markdown));
            std::fflush(stdout);
        });
        wiring.on(presence->others, [this](const std::vector<text::PeerMark>& marks) {
            std::printf("peers %c %zu", tag, marks.size());
            for (const text::PeerMark& mark : marks)
                std::printf(" %s@%zu:%zu", mark.name.c_str(), mark.selection.end.block,
                            mark.selection.end.byte);
            std::printf("\n");
            std::fflush(stdout);
        });
    }

    void view(app::ViewBuilder& vb) {
        vb.vstack([&] {
            vb.text_editor(source, {.view = {.family = render::FontRole::Mono}})
                .caret(presence->mine)
                .peers(presence->others);
            vb.text_view(preview);
        });
    }
};

struct Twins {
    Peer a{'A', crdt::User{"A", core::Color::rgba(0x30, 0xbc, 0xed)}};
    Peer b{'B', crdt::User{"B", core::Color::rgba(0xf5, 0x9e, 0x0b)}};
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
