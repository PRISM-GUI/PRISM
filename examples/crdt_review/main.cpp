// crdt_review: the user edits a shared text while an agent edits a fork of it; a review shows what
// the agent changed -- added text green, removed text struck through, a reformatted word marked --
// and takes each change into the original or drops it (doc/integrations/crdt.md, "Reviewing an
// agent's edits"). The window shows the text, or the review in its place: two pages, switched by
// the button that opens the review and the one that goes back.
//
// Every action logs one line, which the wasm shell sends to console.log:
//
//   review agent <bytes> <hash>                what the agent's own replica holds
//   review open <changes>
//   review original <changes> <bytes> <hash>   the original after an accept or a reject
//
// The hash covers the blocks' text, kinds and spans, as crdt_rich's does, so a review all of whose
// changes were accepted hashes like the agent's copy. tests/web/crdt_review.mjs opens the review,
// accepts every change, and waits for that.
#include <prism/crdt/doc.hpp>
#include <prism/crdt/review.hpp>
#include <prism/prism.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace prism;

namespace {

// What a Document shows, as one string: each block's text, kind, level, info and spans. Two
// documents showing the same thing hash alike, and a word left unbolded changes the hash.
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

// The original's own shape, logged after every accept or reject: once nothing is left to review, it
// has to hash like the agent's copy.
void log_original(const text::Document& document, std::size_t changes) {
    const std::string shown = shape(document);
    std::printf("review original %zu %zu %016zx\n", changes, shown.size(), std::hash<std::string>{}(shown));
    std::fflush(stdout);
}

const char* name_of(crdt::Review::Kind kind) {
    switch (kind) {
        case crdt::Review::Kind::inserted: return "inserted";
        case crdt::Review::Kind::deleted: return "deleted";
        case crdt::Review::Kind::formatted: return "formatted";
    }
    return "";
}

// The review's Document into the one the view draws. A Document cannot be copied (its change hub and
// undo steps are not), so its blocks are, and reset puts them in the same Document the view follows.
void show(const text::Document& from, text::Document& into) {
    std::vector<text::Block> blocks;
    blocks.reserve(from.size());
    for (std::size_t i = 0; i < from.size(); ++i) blocks.push_back(from[i]);
    into.reset(text::Document{std::move(blocks)});
}

} // namespace

// The agent's side: a replica of its own, seeded from the user's when the window opens, and a
// Document bound to it, so what it types is a change a review can show.
struct Agent {
    crdt::Doc doc;
    text::Document text;

    explicit Agent(const crdt::Doc& user) : doc(user.fork()) { doc.bind_rich_text("text", text); }

    void edit() {
        const std::size_t fox = text.text().find("fox");
        text.style({text.position_at(fox), text.position_at(fox + 3)}, text::Style::strong);

        const std::size_t lazy = text.text().find("lazy ");
        text.erase({text.position_at(lazy), text.position_at(lazy + 5)});

        text.insert({1, 0}, "The agent added this line.\n");
    }
};

struct Reviewing {
    crdt::Doc doc;             // the user's replica
    text::Document text;       // what the user edits
    std::unique_ptr<Agent> agent;
    std::optional<crdt::Review> review;
    text::Document shown;   // what the view draws: the review's Document copied block by block
    std::size_t at = 0;     // which change the next Accept or Reject takes

    // Which page shows: the text, or the review. A view is built once and then kept, so the pages
    // are declared once and this field picks the one on screen; start() and stop() switch it.
    core::Field<ui::TabBar<>> mode;

    // Alt, not Ctrl: a page in a browser keeps Ctrl+R, Ctrl+N, Ctrl+P and friends for itself, and an
    // Alt+letter reaches the app instead (chromium takes only Alt+D, Alt+E and Alt+F by default).
    core::Field<ui::Button> open{{.text = "Review the agent's edits", .shortcut = {input::keys::r, input::mods::alt}}};
    core::Field<ui::Button> accept{{.text = "Accept", .shortcut = {input::keys::a, input::mods::alt}}};
    core::Field<ui::Button> reject{{.text = "Reject", .primary = false, .shortcut = {input::keys::x, input::mods::alt}}};
    core::Field<ui::Button> previous{{.text = "Previous", .primary = false, .shortcut = {input::keys::u, input::mods::alt}}};
    core::Field<ui::Button> next{{.text = "Next", .primary = false, .shortcut = {input::keys::i, input::mods::alt}}};
    core::Field<ui::Button> accept_all{{.text = "Accept all", .shortcut = {input::keys::a, input::mods::alt | input::mods::shift}}};
    core::Field<ui::Button> reject_all{{.text = "Reject all", .primary = false,
                                         .shortcut = {input::keys::x, input::mods::alt | input::mods::shift}}};
    core::Field<ui::Button> back{{.text = "Back", .primary = false, .shortcut = {input::keys::r, input::mods::alt}}};
    core::Field<ui::Label<>> status{{.value = ""}};

    Reviewing() {
        open.observe([this](const ui::Button&) { start(); });
        back.observe([this](const ui::Button&) { stop(); });
        accept.observe([this](const ui::Button&) { act(true, false); });
        reject.observe([this](const ui::Button&) { act(false, false); });
        accept_all.observe([this](const ui::Button&) { act(true, true); });
        reject_all.observe([this](const ui::Button&) { act(false, true); });
        previous.observe([this](const ui::Button&) { step(false); });
        next.observe([this](const ui::Button&) { step(true); });
    }

    void attach(app::AppContext&) {
        doc.bind_rich_text("text", text);
        // A local edit after binding, so the sample is the user's own text and never a change.
        text.insert({0, 0}, "The quick brown fox jumps over the lazy dog.\nA second line stays as it is.");

        agent = std::make_unique<Agent>(doc);
        agent->edit();
        const std::string held = shape(agent->text);
        std::printf("review agent %zu %016zx\n", held.size(), std::hash<std::string>{}(held));
        std::printf("review ready\n");
        std::fflush(stdout);
    }

    // Built from the original's state now, so whatever the user typed first is simply not a change.
    void start() {
        review = doc.review(agent->doc, "text");
        show(review->document(), shown);
        at = 0;
        mode.set({.selected = 1});
        std::printf("review open %zu\n", review->size());
        std::fflush(stdout);
        refresh();
    }

    void stop() {
        review.reset();
        status.set(ui::Label<>{""});
        mode.set({.selected = 0});
        std::printf("review closed\n");
        std::fflush(stdout);
    }

    // Accepting writes the change into the original as a local edit; rejecting only drops it here.
    void act(bool take, bool all) {
        if (!review) return;
        if (take && all) review->accept_all();
        else if (take) review->accept(at);
        else if (all) review->reject_all();
        else review->reject(at);

        show(review->document(), shown);
        at = review->size() == 0 ? 0 : std::min(at, review->size() - 1);
        log_original(text, review->size());
        refresh();
    }

    void step(bool forward) {
        if (!review || review->size() == 0) return;
        const std::size_t count = review->size();
        at = forward ? (at + 1) % count : (at + count - 1) % count;
        refresh();
    }

    void refresh() {
        if (!review) {
            status.set(ui::Label<>{""});
            return;
        }
        if (review->size() == 0) {
            status.set(ui::Label<>{"nothing left to review"});
            return;
        }
        const crdt::Review::Change& change = review->changes()[at];
        status.set(ui::Label<>{"change " + std::to_string(at + 1) + " of " + std::to_string(review->size()) +
                               ": " + name_of(change.kind) + " \"" + shown.text(change.range) + "\""});
    }

    void view(app::ViewBuilder& vb) {
        vb.pages(mode, [&] {
            vb.tab("text", [&](app::ViewBuilder& page) {
                page.vstack([&] {
                    page.hstack([&] {
                        page.widget(open);
                        page.spacer();
                    });
                    page.text_editor(text, {.view = {.family = render::FontRole::Mono}, .rich = true});
                });
            });
            vb.tab("review", [&](app::ViewBuilder& page) {
                page.vstack([&] {
                    page.hstack([&] {
                        page.widget(accept);
                        page.widget(reject);
                        page.widget(previous);
                        page.widget(next);
                        page.widget(accept_all);
                        page.widget(reject_all);
                        page.spacer();
                        page.widget(back);
                    });
                    page.widget_readonly(status);
                    page.text_view(shown);
                });
            });
        });
    }
};

int main() {
    Reviewing reviewing;
    return app::run(reviewing, {.title = "Reviewing an agent's edits", .width = 900, .height = 600});
}
