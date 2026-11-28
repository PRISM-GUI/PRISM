// crdt_markdown: one Markdown source, two peers in one window, each its own Doc, synced through the
// real y-protocols messages (`crdt::SyncSession`) as in examples/crdt_twins. Each peer shows the
// source in a mono editor and a read-only preview rebuilt from it on every change, one direction
// only (as examples/widget_gallery/document_tab.cpp does).
//
// The binding never writes: both sources start empty, and the sample below is peer A's local edit,
// so it reaches B through the sync, not through the setup. Every source change logs one line on
// stdout, which the wasm shell sends to console.log: tests/web/crdt_markdown.mjs types on both
// sides in a browser and reads those lines.
#include <prism/crdt/doc.hpp>
#include <prism/crdt/sync.hpp>
#include <prism/prism.hpp>
#ifdef CRDT_MARKDOWN
#include <prism/text/markdown.hpp>
#endif

#include <cstdint>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>

#include <fmt/format.h>

namespace {

using namespace prism;

constexpr std::string_view sample_markdown =
    "# Shared Markdown\n"
    "\n"
    "Two peers, one text: type on either side and the other follows.\n"
    "\n"
    "- a heading, a list and **bold** words\n"
    "- each peer renders its own preview\n"
    "\n"
    "The preview follows the source, never the other way round.\n";

// Without prism-markdown (-Dmarkdown=disabled) the source is shown as it is.
text::Document render_preview(std::string_view source) {
#ifdef CRDT_MARKDOWN
    return text::markdown(source);
#else
    return text::Document{source};
#endif
}

std::uint64_t fnv1a_64(std::string_view text) {
    std::uint64_t hash = 14695981039346656037ull;
    for (char byte : text) {
        hash ^= static_cast<unsigned char>(byte);
        hash *= 1099511628211ull;
    }
    return hash;
}

// The test compares the last line of each peer, so the line carries the whole source, not just what
// changed: the byte count and the hash of the text both peers should hold.
void log_change(char peer, const text::Document& source) {
    const std::string text = source.text();
    fmt::print(stdout, "md {} {} {:016x}\n", peer, text.size(), fnv1a_64(text));
    std::fflush(stdout);
}

// Two halves of one sync, crossed: what A's Doc emits leaves through B's session as a message, and
// the other way round. Each session speaks only for its own Doc; start() is the step1 handshake.
struct Wire {
    Wire(crdt::Doc& a, crdt::Doc& b)
        : a_to_b_(a, [this](std::span<const std::byte> message) { b_to_a_.receive(message); }),
          b_to_a_(b, [this](std::span<const std::byte> message) { a_to_b_.receive(message); }) {
        a_to_b_.start();
        b_to_a_.start();
    }

    crdt::SyncSession a_to_b_;
    crdt::SyncSession b_to_a_;
};

struct Peer {
    explicit Peer(char peer_name) : name(peer_name) {}

    char name;
    text::Document source;
    text::Document preview;
    crdt::Doc doc;
};

struct Twins {
    Peer a{'A'};
    Peer b{'B'};

    core::Field<ui::Label<>> a_title{{.value = "Peer A"}};
    core::Field<ui::Label<>> b_title{{.value = "Peer B"}};

    Wire wire{a.doc, b.doc};
    core::Wiring changes;

    Twins() {
        follow(a);
        follow(b);
    }

    // One handler per peer: a local edit and the same edit arriving from the other replica both
    // come out of the source, so the preview and the log see them the same way.
    void follow(Peer& peer) {
        changes.on(peer.source, [&peer](const text::Change&) {
            peer.preview.assign(render_preview(peer.source.text()));
            log_change(peer.name, peer.source);
        });
    }

    void attach(app::AppContext&) {
        a.doc.bind_text("markdown", a.source);
        b.doc.bind_text("markdown", b.source);
        a.source.insert(a.source.end(), sample_markdown);
        fmt::print(stdout, "md ready\n");
        std::fflush(stdout);
    }

    static void peer_view(app::ViewBuilder& vb, Peer& peer, core::Field<ui::Label<>>& title) {
        vb.vstack([&] {
            vb.widget(title);
            vb.text_editor(peer.source, {.view = {.family = render::FontRole::Mono}, .tab_inserts = true,
                                         .auto_indent = true});
            vb.text_view(peer.preview);
        });
    }

    void view(app::ViewBuilder& vb) {
        vb.hstack([&] {
            peer_view(vb, a, a_title);
            vb.gap(24.f);
            peer_view(vb, b, b_title);
        });
    }
};

} // namespace

int main() {
    Twins twins;
    return app::run(twins, {.title = "Markdown twins", .width = 1200, .height = 700});
}
