// crdt_rich: one rich text shared by two peers in one window, each its own Doc, joined by the real
// y-protocols sync (crdt::Link). Both editors are rich, so Ctrl+B, "# " and a list marker travel as
// well as the characters: what one peer formats, the other shows (doc/integrations/crdt.md, "Shared
// rich text").
//
// Every change logs one line, which the wasm shell sends to console.log:
//
//   rich <A|B> <size> <hash>
//
// The hash covers the blocks' text, kinds and spans, so two peers whose hashes agree show the same
// thing. tests/web/crdt_rich.mjs types on A, bolds a word with Ctrl+B, and waits for B's line to
// carry A's hash.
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

namespace {

// What a peer shows, as one string: each block's text, kind, level, info and spans. Two peers
// showing the same thing hash alike, and a formatting one of them lost changes the hash.
std::string shape(const text::Document& document) {
    std::string out;
    for (std::size_t i = 0; i < document.size(); ++i) {
        const text::Block& block = document[i];
        out += block.text;
        out += '\x1f';   // unit separator: the text ends where its formatting starts
        out += std::to_string(static_cast<int>(block.kind));
        out += ':';
        out += std::to_string(block.level);
        out += ':';
        out += block.info;
        for (const text::Span& span : block.spans) {
            out += ' ';
            out += std::to_string(span.begin);
            out += '-';
            out += std::to_string(span.end);
            out += ':';
            out += std::to_string(static_cast<int>(span.style));
            out += ':';
            out += span.target;
        }
        out += '\x1e';   // record separator: the next block
    }
    return out;
}

} // namespace

struct Peer {
    char tag;   // A or B, in the log
    crdt::Doc doc;
    text::Document text;
    std::unique_ptr<crdt::Presence> presence;   // after bind_rich_text: edits reach its marks in order
    core::Wiring wiring;

    Peer(char peer_tag, crdt::User user) : tag(peer_tag) {
        doc.bind_rich_text("rich", text);
        presence = std::make_unique<crdt::Presence>(doc, "rich", text, std::move(user));
        wiring.on(text, [this](const text::Change&) {
            const std::string shown = shape(text);
            std::printf("rich %c %zu %016zx\n", tag, shown.size(), std::hash<std::string>{}(shown));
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
        vb.text_editor(text, {.view = {.family = render::FontRole::Mono}, .rich = true})
            .caret(presence->mine)
            .peers(presence->others);
    }
};

struct Twins {
    Peer a{'A', crdt::User{"A", core::Color::rgba(0x30, 0xbc, 0xed)}};
    Peer b{'B', crdt::User{"B", core::Color::rgba(0xf5, 0x9e, 0x0b)}};
    crdt::Link link{a.doc, b.doc};

    void attach(app::AppContext&) {
        // A local edit after binding, so the sample reaches B through the sync like any typing, with
        // its heading, its bold word and its list item.
        a.text.assign(text::markdown("# Shared rich text\n\nType on either side, and press Ctrl+B for "
                                     "**bold**.\n\n- a list item\n- another\n"));
        std::printf("rich ready\n");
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
    return app::run(twins, {.title = "Rich text twins", .width = 1200, .height = 700});
}
