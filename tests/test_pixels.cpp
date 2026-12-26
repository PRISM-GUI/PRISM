// Pixel tests: real widgets rendered through the real SDL backend (offscreen driver), at 1x and
// 2x. They check properties of the pixels -- a selection covers exactly its word's ink, an icon
// doesn't overlap its label -- rather than comparing to reference images, so they hold across
// FreeType versions and font hinting while still catching the bugs that only real pixels show.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/event_routing.hpp>
#include <prism/app/widget_tree.hpp>
#include <prism/backends/sdl_font_set.hpp>
#include <prism/backends/sdl_text_measurer.hpp>
#include <prism/backends/sdl_window.hpp>
#include <prism/nodes/diagram.hpp>
#include <prism/nodes/graph.hpp>
#include <prism/render/image_ops.hpp>
#include <prism/widgets/plot.hpp>
#ifdef PRISM_TEST_WEBGPU
#include <prism/backends/wgpu_renderer.hpp>
#endif

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace prism::core {} namespace prism::render {} namespace prism::input {}
namespace prism::ui {} namespace prism::app {}
namespace prism {
using namespace core; using namespace render; using namespace input;
using namespace ui; using namespace app;
}
using namespace prism;

namespace {

struct Frame {
    int w = 0, h = 0;
    std::vector<std::uint8_t> rgba;
    const std::uint8_t* at(int x, int y) const { return &rgba[(static_cast<size_t>(y) * w + x) * 4]; }
    bool differs(const Frame& o, int x, int y, int threshold = 24) const {
        auto *a = at(x, y), *b = o.at(x, y);
        return std::abs(a[0] - b[0]) + std::abs(a[1] - b[1]) + std::abs(a[2] - b[2]) > threshold;
    }
};

// Column ranges [first, last] of x where `ink(x)` holds, merged across gaps below `min_gap`.
template <typename Ink>
std::vector<std::pair<int, int>> runs(int w, int min_gap, Ink ink) {
    std::vector<std::pair<int, int>> out;
    for (int x = 0; x < w; ++x) {
        if (!ink(x)) continue;
        if (!out.empty() && x - out.back().second <= min_gap) out.back().second = x;
        else out.push_back({x, x});
    }
    return out;
}

enum class Via { Sdl, WebGpu };

// One font set, rendering a model's widget tree at a device scale: through an SDL window
// (SDL_Renderer), or offscreen through the WebGPU renderer with the same fonts.
struct Rig {
    static constexpr int w = 480, h = 60;
    explicit Rig(Via via = Via::Sdl) : via(via) {
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
        REQUIRE(SDL_Init(SDL_INIT_VIDEO));
        REQUIRE(TTF_Init());
        REQUIRE(fonts.open(PRISM_TEST_UI_FONT_PATH, PRISM_TEST_MONO_FONT_PATH, 14.f));
    }
    ~Rig() {
        fonts.close();
        TTF_Quit();
        SDL_Quit();
    }

    template <typename Model>
    Frame render(WidgetTree& tree, float scale, const char* name, int width = w, int height = h, float zoom = 1.f) {
        // Every pixel in this file was checked against the classic look: ask for it by name.
        tree.set_theme(prism::classic_dark_theme());
#ifdef PRISM_TEST_WEBGPU
        if (via == Via::WebGpu) return render_webgpu(tree, scale, name);
#endif
        backends::SdlWindow win{1, WindowConfig{.title = name, .width = static_cast<int>(width * scale * zoom),
                                                .height = static_cast<int>(height * scale * zoom),
                                                .decoration = DecorationMode::None}};
        win.ensure_created();
        win.force_device_scale(scale);
        win.set_zoom(zoom);
        tree.set_text_measurer(&measurer);
        auto snap = tree.build_snapshot(width, height, ++version);
        win.render_snapshot(*snap, fonts, /*present=*/false);
        SDL_Surface* raw = SDL_RenderReadPixels(win.renderer(), nullptr);
        REQUIRE(raw);
        SDL_Surface* px = SDL_ConvertSurface(raw, SDL_PIXELFORMAT_RGBA32);
        SDL_DestroySurface(raw);
        REQUIRE(px);
        if (const char* dir = std::getenv("PRISM_PIXEL_DUMP"))   // for looking at a failure
            SDL_SaveBMP(px, (std::string(dir) + "/" + name + ".bmp").c_str());
        Frame f{px->w, px->h, {}};
        for (int y = 0; y < px->h; ++y) {
            auto* row = static_cast<std::uint8_t*>(px->pixels) + static_cast<size_t>(y) * px->pitch;
            f.rgba.insert(f.rgba.end(), row, row + px->w * 4);
        }
        SDL_DestroySurface(px);
        return f;
    }

#ifdef PRISM_TEST_WEBGPU
    Frame render_webgpu(WidgetTree& tree, float scale, const char* name) {
        static auto ctx = backends::WgpuContext::create();
        REQUIRE(ctx);
        tree.set_text_measurer(&measurer);
        auto snap = tree.build_snapshot(w, h, ++version);
        int pw = static_cast<int>(w * scale), ph = static_cast<int>(h * scale);
        auto* f = &fonts;
        Frame out{pw, ph, backends::render_to_pixels(*ctx, *snap, pw, ph, scale, tree.theme().canvas_bg,
                    [f](std::string_view text, float px, FontStyle font, prism::core::Color color) { return f->rasterize(text, px, font, color); })};
        REQUIRE(out.rgba.size() == static_cast<size_t>(pw) * ph * 4);
        if (const char* dir = std::getenv("PRISM_PIXEL_DUMP"))
            if (SDL_Surface* s = SDL_CreateSurfaceFrom(pw, ph, SDL_PIXELFORMAT_RGBA32, out.rgba.data(), pw * 4)) {
                SDL_SaveBMP(s, (std::string(dir) + "/webgpu-" + name + ".bmp").c_str());
                SDL_DestroySurface(s);
            }
        return out;
    }
#endif

    Via via;
    backends::SdlFontSet fonts;
    backends::SdlTextMeasurer measurer{PRISM_TEST_UI_FONT_PATH, PRISM_TEST_MONO_FONT_PATH};
    std::uint64_t version = 0;
};

// Frame pixels per logical pixel: the forced scale, times the display's on a HiDPI desktop.
int device_scale(const Frame& f) { return std::max(1, f.w / Rig::w); }

WidgetNode& first_leaf(WidgetTree& tree) {
    WidgetNode* n = &tree.root();
    while (n->is_container && !n->children.empty()) n = &n->children.front();
    return *n;
}

struct Field1 {
    Field<TextField<>> text;
    void view(WidgetTree::ViewBuilder& vb) { vb.widget(text); }
};

constexpr int ink_threshold = 60;

// Ink: pixels far from the field's background colour, in the text's half of the field.
struct Ink {
    const Frame& f;
    const std::uint8_t* bg;
    explicit Ink(const Frame& frame) : f(frame), bg(frame.at(frame.w - 2, frame.h / 4)) {}
    bool at(int x, int y) const {
        auto* p = f.at(x, y);
        return std::abs(p[0] - bg[0]) + std::abs(p[1] - bg[1]) + std::abs(p[2] - bg[2]) > ink_threshold;
    }
    bool column(int x, int top, int bottom) const {
        for (int y = top; y <= bottom; ++y) if (at(x, y)) return true;
        return false;
    }
};

// The value drawn in a text field: no selection unless `selection` is given.
Frame field_frame(Rig& rig, std::string value, float scale, std::optional<std::pair<size_t, size_t>> selection = {}) {
    Field1 model;
    model.text.set({.value = std::move(value)});
    WidgetTree tree{model};
    if (selection) {
        auto& es = first_leaf(tree).get_or_create<TextEditState>();
        es.anchor = selection->first;
        es.cursor = selection->second;
    }
    std::string tag = "field@" + std::to_string(static_cast<int>(scale)) + "x-" + std::to_string(rig.version);
    return rig.render<Field1>(tree, scale, tag.c_str());
}

void check_selection_covers_its_word(float scale, Via via = Via::Sdl) {
    Rig rig{via};
    // The selected word sits far along the line: measurement drift grows with distance.
    std::string before = "The quick brown fox jumps over the";
    std::string word = " lazy";
    std::string full = before + word + " dog";
    Frame the = field_frame(rig, before, scale);
    Frame the_quick = field_frame(rig, before + word, scale);
    Frame plain = field_frame(rig, full, scale);
    Frame selected = field_frame(rig, full, scale, std::pair<size_t, size_t>{before.size() + 1, before.size() + word.size()});
    int s = device_scale(plain);

    // Glyph rows, from the plain frame.
    Ink ink{plain};
    int top = -1, bottom = -1;
    for (int y = 0; y < plain.h; ++y)
        for (int x = 0; x < plain.w - 4 * s; ++x)
            if (ink.at(x, y)) { if (top < 0) top = y; bottom = y; break; }
    REQUIRE(top > 0);

    // Each word's ink is what the longer text adds: rendering is left-aligned and positional.
    auto last_ink = [&](const Frame& f) {
        Ink k{f};
        int last = -1;
        for (int x = 0; x < f.w - 4 * s; ++x) if (k.column(x, top, bottom)) last = x;
        return last;
    };
    auto first_ink_after = [&](const Frame& f, int after) {
        Ink k{f};
        for (int x = after + 1; x < f.w - 4 * s; ++x) if (k.column(x, top, bottom)) return x;
        return -1;
    };
    int the_end = last_ink(the);
    int quick_begin = first_ink_after(the_quick, the_end);
    int quick_end = last_ink(the_quick);
    int brown_begin = first_ink_after(plain, quick_end);
    REQUIRE(quick_begin > the_end);
    REQUIRE(brown_begin > quick_end);

    // The highlight's extent, on a row inside it but above the glyphs (the line is taller).
    auto highlight = runs(plain.w, 0, [&](int x) { return selected.differs(plain, x, top - 1); });
    REQUIRE_FALSE(highlight.empty());
    int left = highlight.front().first, right = highlight.back().second;

    INFO("scale " << scale << ": highlight [" << left << ", " << right << "], word ink ["
         << quick_begin << ", " << quick_end << "], previous word ends " << the_end << ", next starts " << brown_begin);
    int slack = s;   // one device pixel of antialiasing either way
    CHECK(left <= quick_begin + slack);
    CHECK(right >= quick_end - slack);
    CHECK(left > the_end - slack);
    CHECK(right < brown_begin + slack);
}

struct RowModel {
    Field<TreeRow> row;
    void view(WidgetTree::ViewBuilder& vb) { vb.widget(row); }
};

Frame row_frame(Rig& rig, std::string label, float scale) {
    RowModel model;
    model.row.set({.id = 1, .label = std::move(label), .icon = std::string{"\xef\x81\xbb"},
                   .depth = 0, .has_children = true});
    WidgetTree tree{model};
    std::string tag = "tree-row@" + std::to_string(static_cast<int>(scale)) + "x-" + std::to_string(rig.version);
    return rig.render<RowModel>(tree, scale, tag.c_str());
}

void check_icon_clear_of_label(float scale, Via via = Via::Sdl) {
    Rig rig{via};
    Frame icon_only = row_frame(rig, "", scale);
    Frame with_label = row_frame(rig, "examples", scale);
    int s = device_scale(icon_only);
    Ink ink{icon_only};
    int band = 24 * s;
    int icon_end = -1;
    for (int x = 0; x < icon_only.w - 4 * s; ++x) if (ink.column(x, 0, band)) icon_end = x;
    int label_begin = -1;
    for (int x = 0; x < with_label.w && label_begin < 0; ++x)
        for (int y = 0; y < band; ++y)
            if (with_label.differs(icon_only, x, y)) { label_begin = x; break; }
    INFO("scale " << scale << ": icon ink ends " << icon_end << ", label ink begins " << label_begin);
    REQUIRE(icon_end > 0);
    REQUIRE(label_begin > 0);
    CHECK(label_begin - icon_end >= 2 * s);
}

} // namespace

// In a Hebrew text field, an English word after the Hebrew one is drawn first, on the left (a
// right-to-left line), and in its own left-to-right order. The window's renderer once shaped the
// whole string as one run, which drew the word backwards. The line is right-aligned, so the word
// sits at a fractional pixel: it is compared by which word its ink looks most like, "ab" or "ba".
void check_english_word_in_hebrew_line(float scale) {
    Rig rig;
    const std::string hebrew = "\xd7\xa9\xd7\x9c\xd7\x95\xd7\x9d";
    Frame ab = field_frame(rig, "ab", scale);
    Frame ba = field_frame(rig, "ba", scale);
    Frame line = field_frame(rig, hebrew + " ab", scale);
    int s = device_scale(ab);
    int width = rig.fonts.rasterize("ab", 14.f * s, FontRole::Ui)->width;
    int y0 = 6 * s, y1 = 24 * s;   // the field's text, inside its padding
    auto ink_start = [&](const Frame& f) {
        Ink ink(f);
        for (int x = 0; x < f.w; ++x) if (ink.column(x, y0, y1)) return x;
        return -1;
    };
    // Pixels that differ between the first `width` columns of ink of two frames.
    auto distance = [&](const Frame& a, const Frame& b) {
        int xa = ink_start(a), xb = ink_start(b), n = 0;
        REQUIRE(xa >= 0);
        REQUIRE(xb >= 0);
        for (int dx = 0; dx < width; ++dx)
            for (int y = y0; y < y1; ++y) {
                auto *p = a.at(xa + dx, y), *q = b.at(xb + dx, y);
                n += std::abs(p[0] - q[0]) + std::abs(p[1] - q[1]) + std::abs(p[2] - q[2]) > 24 ? 1 : 0;
            }
        return n;
    };
    CHECK(distance(line, ab) < distance(line, ba));
    CHECK(ink_start(line) > ink_start(ab) + 4 * s);   // and the line is right-aligned
}

TEST_CASE("an English word in a Hebrew line is drawn on the left, in order, at 1x") { check_english_word_in_hebrew_line(1.f); }
TEST_CASE("an English word in a Hebrew line is drawn on the left, in order, at 2x") { check_english_word_in_hebrew_line(2.f); }

struct ZoomedLabel {
    Field<std::string> text{"The quick brown fox"};
    void view(WidgetTree::ViewBuilder& vb) { vb.widget(text); }
};

TEST_CASE("a zoom of 2 draws what a screen twice as dense draws: text at its size, not stretched") {
    Rig rig;
    ZoomedLabel model;
    WidgetTree dense(model), zoomed(model);
    const auto a = rig.render<ZoomedLabel>(dense, 2.f, "dense");
    const auto b = rig.render<ZoomedLabel>(zoomed, 1.f, "zoomed", Rig::w, Rig::h, 2.f);
    REQUIRE(a.w == b.w);
    CHECK(a.rgba == b.rgba);
}

// Text is tinted by its colour as it is drawn, which would change the picture too.
void check_emoji_keeps_its_colours(float scale, Via via = Via::Sdl) {
    Rig rig{via};
    const auto count = [](const Frame& f, int r, int g, int b) {
        int n = 0;
        for (int y = 0; y < f.h; ++y)
            for (int x = 0; x < f.w; ++x) {
                const auto* p = f.at(x, y);
                n += std::abs(p[0] - r) + std::abs(p[1] - g) + std::abs(p[2] - b) < 40;
            }
        return n;
    };
    const Frame red = field_frame(rig, "one \U0001F534", scale), green = field_frame(rig, "one \U0001F7E2", scale);
    CHECK((count(red, 221, 46, 68) > 40 * scale && count(red, 120, 177, 89) == 0));
    CHECK((count(green, 120, 177, 89) > 40 * scale && count(green, 221, 46, 68) == 0));
}

TEST_CASE("an emoji is drawn in its own colours, at 1x") { check_emoji_keeps_its_colours(1.f); }
TEST_CASE("an emoji is drawn in its own colours, at 2x (HiDPI)") { check_emoji_keeps_its_colours(2.f); }
TEST_CASE("a selection covers exactly its word, at 1x") { check_selection_covers_its_word(1.f); }
TEST_CASE("a selection covers exactly its word, at 2x (HiDPI)") { check_selection_covers_its_word(2.f); }
TEST_CASE("a tree row's icon is clear of its label, at 1x") { check_icon_clear_of_label(1.f); }
TEST_CASE("a tree row's icon is clear of its label, at 2x") { check_icon_clear_of_label(2.f); }

namespace {
struct Fruits {
    std::vector<std::string> name = {"alpha", "beta", "gamma", "delta", "bravo"};
    size_t column_count() const { return 1; }
    size_t row_count() const { return name.size(); }
    std::string_view header(size_t) const { return "Name"; }
    std::string cell_text(size_t r, size_t) const { return name[r]; }
};
struct FruitTable {
    Fruits data;
    Field<std::string> text;
    bool box = true;
    void view(WidgetTree::ViewBuilder& vb) {
        if (box) vb.table(data).filter(text);
        else vb.table(data);
    }
};

WidgetNode* table_node(WidgetNode& n) {
    if (n.layout_kind == LayoutKind::Table) return &n;
    for (auto& c : n.children)
        if (auto* t = table_node(c)) return t;
    return nullptr;
}

struct TableShot {
    Frame frame;
    int row_h = 0;   // device pixels
};

TableShot table_frame(Rig& rig, bool box, std::string filter, float scale) {
    FruitTable model;
    model.box = box;
    model.text.set(std::move(filter));
    WidgetTree tree{model};
    std::string tag = "table@" + std::to_string(static_cast<int>(scale)) + "x-" + std::to_string(rig.version);
    Frame f = rig.render<FruitTable>(tree, scale, tag.c_str(), Rig::w, 200);
    auto* n = table_node(tree.root());
    REQUIRE(n);
    auto& ts = **std::any_cast<std::shared_ptr<TableState>>(&n->edit_state);
    return {std::move(f), static_cast<int>(ts.row_height.raw()) * std::max(1, f.w / Rig::w)};
}

// Pixels in rows [top, bottom) of `b` that differ from `a` drawn `a_shift` rows lower.
int differing(const Frame& a, const Frame& b, int top, int bottom, int a_shift = 0) {
    int n = 0;
    for (int y = top; y < bottom; ++y)
        for (int x = 0; x < a.w; ++x) {
            auto *p = a.at(x, y + a_shift), *q = b.at(x, y);
            n += std::abs(p[0] - q[0]) + std::abs(p[1] - q[1]) + std::abs(p[2] - q[2]) > 24;
        }
    return n;
}

// The box takes the top row: the "Filter" placeholder is drawn there, the header one row lower,
// drawn as it is in a table without the box.
void check_filter_box_above_header(float scale) {
    Rig rig;
    auto boxed = table_frame(rig, true, "", scale);
    auto plain = table_frame(rig, false, "", scale);
    int rh = boxed.row_h, s = device_scale(boxed.frame);
    REQUIRE(rh > 0);
    int placeholder = 0;
    auto bg = boxed.frame.at(boxed.frame.w - 4 * s, rh / 2);
    for (int x = 6 * s; x < boxed.frame.w / 2; ++x)
        for (int y = 4 * s; y < rh - 4 * s; ++y) {
            auto* p = boxed.frame.at(x, y);
            placeholder += std::abs(p[0] - bg[0]) + std::abs(p[1] - bg[1]) + std::abs(p[2] - bg[2]) > ink_threshold;
        }
    INFO("scale " << scale << ", row " << rh << " px");
    CHECK(placeholder > 10 * s * s);
    CHECK(differing(boxed.frame, plain.frame, 1, rh - 1, rh) == 0);
}

// Filtered by "b", the table draws two rows (beta, bravo): below them, it is the same as a table
// filtered to nothing.
void check_filter_paints_matching_rows_only(float scale) {
    Rig rig;
    auto some = table_frame(rig, true, "b", scale);
    auto none = table_frame(rig, true, "zzz", scale);
    int rh = some.row_h;
    REQUIRE(rh > 0);
    INFO("scale " << scale << ", row " << rh << " px");
    CHECK(differing(some.frame, none.frame, 2 * rh, 4 * rh) > 0);
    CHECK(differing(some.frame, none.frame, 4 * rh, some.frame.h) == 0);
}
} // namespace

TEST_CASE("a table's filter box sits above its header, with its placeholder, at 1x") { check_filter_box_above_header(1.f); }
TEST_CASE("a table's filter box sits above its header, with its placeholder, at 2x") { check_filter_box_above_header(2.f); }
TEST_CASE("a filtered table paints its matching rows only, at 1x") { check_filter_paints_matching_rows_only(1.f); }
TEST_CASE("a filtered table paints its matching rows only, at 2x") { check_filter_paints_matching_rows_only(2.f); }

#ifdef PRISM_TEST_WEBGPU
// The same properties through the WebGPU renderer: text measured by SDL_ttf must land where the
// GPU draws it, at 1x and 2x.
TEST_CASE("webgpu: an emoji is drawn in its own colours, at 1x") { check_emoji_keeps_its_colours(1.f, Via::WebGpu); }
TEST_CASE("webgpu: a selection covers exactly its word, at 1x") { check_selection_covers_its_word(1.f, Via::WebGpu); }
TEST_CASE("webgpu: a selection covers exactly its word, at 2x (HiDPI)") { check_selection_covers_its_word(2.f, Via::WebGpu); }
TEST_CASE("webgpu: a tree row's icon is clear of its label, at 1x") { check_icon_clear_of_label(1.f, Via::WebGpu); }
TEST_CASE("webgpu: a tree row's icon is clear of its label, at 2x") { check_icon_clear_of_label(2.f, Via::WebGpu); }
#endif

namespace {
struct LevelNode {
    Field<Slider<>> level{{.value = 0.75}};
    WidgetId id = 0;
    std::vector<nodes::Port*> ports() { return {}; }
    void view(WidgetTree::ViewBuilder& vb) { id = vb.widget(level).node_ref.id; }
};

struct ZoomedBoard {
    LevelNode node;
    nodes::Graph graph;
    nodes::NodeId a = graph.add(node, {.title = "Level", .family = "math", .at = Point{X{60}, Y{80}}});
    void view(WidgetTree::ViewBuilder& vb) { vb.node_board(graph); }
};

bool near_color(const std::uint8_t* p, Color c) {
    return std::abs(p[0] - c.r) + std::abs(p[1] - c.g) + std::abs(p[2] - c.b) < 12;
}

// The bounding box of the pixels of colour `c`, in logical pixels.
std::optional<Rect> pixels_of(const Frame& f, Color c, int s) {
    int x0 = f.w, y0 = f.h, x1 = -1, y1 = -1;
    for (int y = 0; y < f.h; ++y)
        for (int x = 0; x < f.w; ++x)
            if (near_color(f.at(x, y), c)) {
                x0 = std::min(x0, x); y0 = std::min(y0, y);
                x1 = std::max(x1, x); y1 = std::max(y1, y);
            }
    if (x1 < 0) return std::nullopt;
    const float k = 1.f / static_cast<float>(s);
    return Rect{Point{X{x0 * k}, Y{y0 * k}}, Size{Width{(x1 + 1 - x0) * k}, Height{(y1 + 1 - y0) * k}}};
}

bool contains(Rect outer, Rect inner, float slack) {
    return inner.origin.x.raw() >= outer.origin.x.raw() - slack && inner.origin.y.raw() >= outer.origin.y.raw() - slack
        && inner.origin.x.raw() + inner.extent.w.raw() <= outer.origin.x.raw() + outer.extent.w.raw() + slack
        && inner.origin.y.raw() + inner.extent.h.raw() <= outer.origin.y.raw() + outer.extent.h.raw() + slack;
}
}

TEST_CASE("a slider in a node at zoom 0.5 is drawn where it is hit") {
    constexpr int width = 800, height = 600;
    Rig rig;
    ZoomedBoard model;
    model.graph.set_view({.pan = {}, .zoom = 0.5f});
    WidgetTree tree{model};
    Frame f = rig.render<ZoomedBoard>(tree, 1.f, "zoomed-slider", width, height);
    auto snap = tree.build_snapshot(width, height, ++rig.version);
    const Color accent = tree.theme().accent;
    const auto hit = input::find_widget_rect(*snap, model.node.id);   // where clicks reach the slider
    REQUIRE(hit);
    auto seen = pixels_of(f, accent, std::max(1, f.w / width));
    REQUIRE(seen);
    INFO("slider hit at " << hit->origin.x.raw() << "," << hit->origin.y.raw() << " " << hit->extent.w.raw()
         << "x" << hit->extent.h.raw() << "; accent pixels at " << seen->origin.x.raw() << "," << seen->origin.y.raw()
         << " " << seen->extent.w.raw() << "x" << seen->extent.h.raw());
    CHECK(contains(*hit, *seen, 1.f));
    CHECK(seen->extent.w.raw() == doctest::Approx(Widget<Slider<>>::thumb_len * 0.5f).epsilon(0.2));

    const Point at = seen->origin + Offset{DX{seen->extent.w.raw() / 2}, DY{seen->extent.h.raw() / 2}};
    app::widget_detail::route_event(tree, snap.get(), MouseButton{at, buttons::left, true});
    CHECK(model.node.level.get().value == doctest::Approx(0.75).epsilon(0.1));
    snap = tree.build_snapshot(width, height, ++rig.version);
    app::widget_detail::route_event(tree, snap.get(), MouseMove{at - Offset{DX{40}, DY{0}}, 1});
    CHECK(model.node.level.get().value < 0.6);
}

namespace {
// A board alone in the window with one node at the top, so the bottom of the board is bare grid.
struct GridBoard {
    LevelNode node;
    nodes::Graph graph;
    nodes::NodeId a = graph.add(node, {.title = "Level", .family = "math", .at = Point{X{40}, Y{40}}});
    void view(WidgetTree::ViewBuilder& vb) { vb.node_board(graph); }
};

// Whether logical (x, y) holds a grid dot: a pixel within one of it is nearer the grid's colour
// than the board's background, however much of the backing it covers after antialiasing.
bool on_grid(const Frame& f, Color grid, Color bg, int x, int y, int s) {
    const auto color_gap = [](const std::uint8_t* p, Color c) {
        return std::abs(p[0] - c.r) + std::abs(p[1] - c.g) + std::abs(p[2] - c.b);
    };
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
            const std::uint8_t* p = f.at(x * s + dx, y * s + dy);
            if (color_gap(p, grid) < color_gap(p, bg)) return true;
        }
    return false;
}
}

TEST_CASE("the board's grid is a dot every 20 units at zoom 1, and every 10 at zoom 0.5") {
    constexpr int width = 480, height = 320;
    Rig rig;
    GridBoard model;
    WidgetTree tree{model};
    const Color grid = tree.theme().node_grid, bg = tree.theme().node_board_bg;

    Frame one = rig.render<GridBoard>(tree, 1.f, "grid-at-1", width, height);
    const int s = std::max(1, one.w / width);
    CHECK(on_grid(one, grid, bg, 240, 280, s));
    CHECK_FALSE(on_grid(one, grid, bg, 250, 280, s));   // the half step, with dots 20 px apart

    model.graph.set_view({.pan = {}, .zoom = 0.5f});
    Frame half = rig.render<GridBoard>(tree, 1.f, "grid-at-0.5", width, height);
    const int sh = std::max(1, half.w / width);
    CHECK(on_grid(half, grid, bg, 240, 280, sh));
    CHECK(on_grid(half, grid, bg, 250, 280, sh));       // dots 10 px apart reach here too
    CHECK_FALSE(on_grid(half, grid, bg, 245, 280, sh));
}

namespace {
// Two cards side by side, linked: the link crosses the bare board between them.
struct LinkedCards {
    nodes::Diagram diagram;
    nodes::CardId a = diagram.add({.title = "caller", .at = Point{X{20}, Y{40}}});
    nodes::CardId b = diagram.add({.title = "callee", .at = Point{X{340}, Y{40}}});
    LinkedCards() { diagram.link(a, b); }
    void view(WidgetTree::ViewBuilder& vb) { vb.diagram(diagram); }
};

bool column_has(const Frame& f, Color c, int x, int s) {
    for (int y = 0; y < f.h; ++y)
        if (near_color(f.at(x * s, y), c)) return true;
    return false;
}
}

TEST_CASE("a diagram's link is painted in the wire colour between its two cards") {
    constexpr int width = 480, height = 320;
    Rig rig;
    LinkedCards model;
    WidgetTree tree{model};
    const Color wire = tree.theme().node_wires[0];
    Frame f = rig.render<LinkedCards>(tree, 1.f, "diagram-link", width, height);
    const int s = std::max(1, f.w / width);
    CHECK(column_has(f, wire, 200, s));
    CHECK(column_has(f, wire, 250, s));
    CHECK(column_has(f, wire, 300, s));
}

namespace {
struct PictureModel {
    Field<Picture> picture;
    void view(WidgetTree::ViewBuilder& vb) { vb.widget(picture); }
};
} // namespace

// The SDL texture upload has to know how many bytes a pixel is: an rgb565 image read as rgba8888
// reads past every row and draws garbage.
TEST_CASE("an rgb565 image and its rgba8888 conversion render the same pixels") {
    // A checkerboard of two colours the 565 packing keeps apart, at the picture's own size.
    std::vector<std::uint16_t> words;
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 16; ++x)
            words.push_back(static_cast<std::uint16_t>((x < 8) == (y < 8) ? 0xF800 : 0x07E0));
    const auto packed = *Image::from_rgb565(16, 16, std::move(words));
    const auto rgba = converted(packed, PixelFormat::rgba8888);
    REQUIRE(rgba);
    REQUIRE(rgba->format() == PixelFormat::rgba8888);

    Rig rig;
    PictureModel packed_page{.picture = {{.image = packed}}};
    WidgetTree packed_tree{packed_page};
    const Frame packed_frame = rig.render<PictureModel>(packed_tree, 1.f, "rgb565-picture");

    PictureModel rgba_page{.picture = {{.image = rgba}}};
    WidgetTree rgba_tree{rgba_page};
    const Frame rgba_frame = rig.render<PictureModel>(rgba_tree, 1.f, "rgba-picture");

    REQUIRE(packed_frame.w == rgba_frame.w);
    REQUIRE(packed_frame.h == rgba_frame.h);
    int differing = 0;
    for (int y = 0; y < packed_frame.h; ++y)
        for (int x = 0; x < packed_frame.w; ++x) differing += packed_frame.differs(rgba_frame, x, y, 3) ? 1 : 0;
    CHECK(differing == 0);
}

namespace {

// Reads a window's pixel at (x, y), device pixels.
std::array<std::uint8_t, 3> pixel_at(backends::SdlWindow& win, int x, int y) {
    SDL_Surface* raw = SDL_RenderReadPixels(win.renderer(), nullptr);
    REQUIRE(raw);
    SDL_Surface* px = SDL_ConvertSurface(raw, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(raw);
    REQUIRE(px);
    const auto* p = static_cast<const std::uint8_t*>(px->pixels) + static_cast<size_t>(y) * px->pitch + x * 4;
    std::array<std::uint8_t, 3> out{p[0], p[1], p[2]};
    SDL_DestroySurface(px);
    return out;
}

void render_image_frame(backends::SdlWindow& win, backends::SdlFontSet& fonts, const std::shared_ptr<const Image>& img) {
    SceneSnapshot snap;
    snap.viewport = Size{Width{64}, Height{64}};
    snap.overlay.image(img, Rect{Point{X{0}, Y{0}}, Size{Width{64}, Height{64}}});
    win.render_snapshot(snap, fonts, /*present=*/false);
}

} // namespace

// An image rewritten in place keeps its id, so the backend keeps its texture: it must upload the
// new rows, or the window keeps showing the old picture.
TEST_CASE("an image rewritten in place shows its new pixels in the same window") {
    Rig rig;
    backends::SdlWindow win{1, WindowConfig{.title = "rewrite", .width = 64, .height = 64,
                                            .decoration = DecorationMode::None}};
    win.ensure_created();
    win.force_device_scale(1.f);
    std::vector<std::uint8_t> red;
    for (int i = 0; i < 4 * 4; ++i) red.insert(red.end(), {220, 20, 20, 255});
    auto img = *Image::from_rgba(4, 4, std::move(red));
    render_image_frame(win, rig.fonts, img);
    CHECK(pixel_at(win, 8, 8)[0] > 180);
    CHECK(pixel_at(win, 8, 56)[0] > 180);

    // The bottom half turns green.
    REQUIRE(Image::rewrite(img, 2, 4, [](std::span<std::uint8_t> px) {
        for (std::size_t i = 4 * 4 * 2; i < px.size(); i += 4) { px[i] = 20; px[i + 1] = 220; px[i + 2] = 20; }
    }));
    render_image_frame(win, rig.fonts, img);
    const auto top = pixel_at(win, 8, 8), bottom = pixel_at(win, 8, 56);
    INFO("top " << int(top[0]) << "," << int(top[1]) << " bottom " << int(bottom[0]) << "," << int(bottom[1]));
    CHECK(top[0] > 180);
    CHECK(bottom[1] > 180);
    CHECK(bottom[0] < 60);
}

namespace {

// A widget that is nothing but a gradient: the draw command through the real renderer.
struct GradientBox {
    prism::render::Gradient fill;
    bool operator==(const GradientBox&) const = default;
};

} // namespace

namespace prism::ui {
template <>
struct Widget<GradientBox> {
    static constexpr FocusPolicy focus_policy = FocusPolicy::none;

    static void record(DrawList& dl, const Field<GradientBox>& f, WidgetNode& node) {
        // A fixed box: a leaf is measured from what it draws, and its allocation is 0 x 0 then.
        (void)node;
        const Rect box{Point{X{0}, Y{0}}, Size{Width{240}, Height{40}}};
        dl.gradient_rect(box, value(f).fill);
    }
    static void handle_input(Field<GradientBox>&, const InputEvent&, WidgetNode&) {}
};
} // namespace prism::ui

namespace {

struct GradientModel {
    Field<GradientBox> box{GradientBox{prism::render::Gradient{prism::Color::rgba(44, 160, 178),
                                                               prism::Color::rgba(59, 130, 246)}}};
    void view(WidgetTree::ViewBuilder& vb) { vb.widget(box); }
};

bool close_to(const std::uint8_t* px, prism::Color want, int tol) {
    for (int k = 0; k < 3; ++k) {
        const int got = k == 0 ? px[0] : (k == 1 ? px[1] : px[2]);
        const int expected = k == 0 ? want.r : (k == 1 ? want.g : want.b);
        if (std::abs(got - expected) > tol) return false;
    }
    return true;
}

} // namespace

TEST_CASE("a gradient renders from its start colour to its end colour") {
    Rig rig;
    GradientModel model;
    WidgetTree tree{model};
    const Frame frame = rig.render<GradientModel>(tree, 1.f, "gradient", 240, 40);

    const prism::Color from = prism::Color::rgba(44, 160, 178);
    const prism::Color to = prism::Color::rgba(59, 130, 246);
    const prism::Color middle = prism::Color::rgba(51, 145, 212);
    const int y = frame.h / 2;

    CHECK(close_to(frame.at(4, y), from, 24));
    CHECK(close_to(frame.at(frame.w / 2, y), middle, 24));
    CHECK(close_to(frame.at(frame.w - 5, y), to, 24));
    CHECK(std::abs(frame.at(4, y)[2] - frame.at(frame.w - 5, y)[2]) > 20);   // it really runs

    const auto* top = frame.at(frame.w / 2, y);
    const auto* bottom = frame.at(frame.w / 2, std::min(frame.h - 5, y + 6));
    CHECK(std::abs(top[2] - bottom[2]) <= 3);   // a horizontal gradient does not change down a column
}

namespace {

// An editor alone in the window with a peer's presence over its second line. No padding, no
// gutter: the view's coordinates are the frame's.
struct PeerEditor {
    text::Document doc{"first line\nsecond line"};
    Field<std::vector<text::PeerMark>> peers;
    std::shared_ptr<text::View> shown;
    void view(WidgetTree::ViewBuilder& vb) {
        auto handle = vb.text_editor(doc, {.view = {.family = FontRole::Mono, .padding = 0}});
        shown = handle.view;
        std::move(handle).peers(peers);
    }
};

// "second" selected on the second line, the peer's caret at its end.
text::PeerMark second_word() {
    return text::PeerMark{text::Range{{1, 0}, {1, 6}}, Color::rgba(48, 188, 237), "B"};
}

struct PeerFrames {
    Frame plain, marked;
    core::Rect caret;          // the peer's caret, in frame coordinates (the view's own)
    float selection_right = 0.f;   // where its selection ends
};

PeerFrames render_peer(Rig& rig, float scale, text::PeerMark mark) {
    PeerEditor model;
    WidgetTree tree{model};
    PeerFrames out;
    out.plain = rig.render<PeerEditor>(tree, scale, "peer-plain");
    model.peers.set({mark});
    out.marked = rig.render<PeerEditor>(tree, scale, "peer-mark");
    out.caret = model.shown->caret_rect(mark.selection.end);
    out.selection_right = model.shown->caret_x(mark.selection.end);
    return out;
}

// The columns that differ between the two frames on the last row of the caret's line: the
// selection's tint. That row is clear of the glyphs and of the peer's flag, both of which stand
// above it; its caret bar lies inside the selection.
std::pair<int, int> tint_extent(const PeerFrames& f, int s) {
    const float k = static_cast<float>(s);
    const int row = static_cast<int>((f.caret.origin.y.raw() + f.caret.extent.h.raw()) * k) - 1;
    int left = f.marked.w, right = -1;
    for (int y = std::max(0, row - s + 1); y <= row; ++y)
        for (int x = 0; x < f.marked.w; ++x)
            if (f.marked.differs(f.plain, x, y, 10)) {
                left = std::min(left, x);
                right = std::max(right, x);
            }
    return {left, right};
}

void check_peer_mark(float scale) {
    Rig rig;
    const text::PeerMark mark = second_word();
    const PeerFrames f = render_peer(rig, scale, mark);
    const int s = device_scale(f.marked);

    // The caret: a 2 px bar in the peer's colour, on the peer's line.
    const float k = static_cast<float>(s);
    const int x = static_cast<int>((f.caret.origin.x.raw() + 1.f) * k);
    const int y = static_cast<int>((f.caret.origin.y.raw() + f.caret.extent.h.raw() / 2.f) * k);
    INFO("scale " << scale << ": peer caret at " << x << ", " << y);
    CHECK(near_color(f.marked.at(x, y), mark.color));
    CHECK_FALSE(near_color(f.plain.at(x, y), mark.color));

    // Its name's flag, in the same colour, above the caret's line.
    const auto seen = pixels_of(f.marked, mark.color, s);
    REQUIRE(seen.has_value());
    CHECK(seen->origin.y.raw() < f.caret.origin.y.raw());

    // Its selection, tinted from the line's start to its end.
    const auto [left, right] = tint_extent(f, s);
    INFO("scale " << scale << ": tint [" << left << ", " << right << "], the selection ends at "
         << static_cast<int>(f.selection_right * k));
    CHECK(left <= s);
    CHECK(std::abs(right - static_cast<int>(f.selection_right * k)) <= 3 * s);
}

} // namespace

TEST_CASE("a peer's mark is its colour at the caret and tints its selection, at 1x") { check_peer_mark(1.f); }
TEST_CASE("a peer's mark is its colour at the caret and tints its selection, at 2x (HiDPI)") { check_peer_mark(2.f); }

namespace {

// A code editor with line numbers, no padding: the view's coordinates are the frame's.
struct ChangedLines {
    text::Document doc{"one\ntwo\nthree\nfour"};
    std::shared_ptr<text::View> shown;
    void view(WidgetTree::ViewBuilder& vb) {
        shown = vb.text_editor(doc, {.view = {.family = FontRole::Mono, .padding = 0, .line_numbers = true}}).view;
    }
};

// An added second line: a bar in the gutter, beside that line only, left of the text.
void check_line_change_bar(float scale) {
    Rig rig;
    ChangedLines model;
    WidgetTree tree{model};
    const Frame plain = rig.render<ChangedLines>(tree, scale, "changes-plain");
    model.doc.set_line_changes({text::LineChange{1, 1, text::LineChangeKind::added}});
    const Frame marked = rig.render<ChangedLines>(tree, scale, "changes-added");
    const int s = device_scale(marked);
    const float k = static_cast<float>(s);
    const core::Rect line = model.shown->caret_rect({1, 0});
    const float text_left = line.origin.x.raw();

    int top = marked.h, bottom = -1, right = -1, green = 0, seen = 0;
    for (int y = 0; y < marked.h; ++y)
        for (int x = 0; x < marked.w; ++x)
            if (marked.differs(plain, x, y, 10)) {
                top = std::min(top, y);
                bottom = std::max(bottom, y);
                right = std::max(right, x);
                const auto* px = marked.at(x, y);
                ++seen;
                if (px[1] > px[0] + 30 && px[1] > px[2] + 30) ++green;
            }
    INFO("scale " << scale << ": changed rows " << top << ".." << bottom << ", right " << right);
    REQUIRE(seen > 0);
    CHECK(right < static_cast<int>(text_left * k));                                  // in the gutter
    CHECK(top >= static_cast<int>(line.origin.y.raw() * k) - s);                     // not above line 2
    CHECK(bottom <= static_cast<int>((line.origin.y.raw() + line.extent.h.raw()) * k) + s);   // nor below
    CHECK(green * 2 > seen);                                                         // mostly green
}

} // namespace

// A missed line has a stripe at the gutter's left edge beside that line only; a covered one has none.
TEST_CASE("a line no test ran has a red stripe at the gutter's edge") {
    Rig rig;
    ChangedLines model;
    WidgetTree tree{model};
    const Frame plain = rig.render<ChangedLines>(tree, 1.f, "coverage-plain");
    model.doc.set_line_coverage({text::LineCoverage{0, true}, text::LineCoverage{1, false}});
    const Frame marked = rig.render<ChangedLines>(tree, 1.f, "coverage");
    const int s = device_scale(marked);
    const auto rows = [&](std::size_t line) {
        const core::Rect at = model.shown->caret_rect({line, 0});
        return std::pair{static_cast<int>(at.origin.y.raw()) * s, static_cast<int>(at.origin.y.raw() + at.extent.h.raw()) * s};
    };
    const auto red_at_edge = [&](std::size_t line) {
        const auto [top, bottom] = rows(line);
        int red = 0;
        for (int y = top + 1; y < bottom - 1; ++y) red += marked.at(s, y)[0] > marked.at(s, y)[1] + 30;
        return red;
    };
    const auto numbers_changed = [&](std::size_t line) {
        const auto [top, bottom] = rows(line);
        const int right = static_cast<int>(model.shown->caret_rect({line, 0}).origin.x.raw()) * s;
        for (int y = top + 1; y < bottom - 1; ++y)
            for (int x = 4 * s; x < right; ++x)
                if (marked.differs(plain, x, y, 10)) return true;
        return false;
    };
    CHECK(red_at_edge(1) > 5);
    CHECK(red_at_edge(0) == 0);
    CHECK(red_at_edge(2) == 0);
    CHECK(numbers_changed(0));
    CHECK(numbers_changed(1));
    CHECK_FALSE(numbers_changed(2));
}

TEST_CASE("an added line shows a green bar in the gutter beside it, at 1x") { check_line_change_bar(1.f); }
TEST_CASE("an added line shows a green bar in the gutter beside it, at 2x (HiDPI)") { check_line_change_bar(2.f); }

namespace {

// A log_view: a red span on the first line, a link on the second.
struct LogLines {
    text::Document doc{"error: red text\nopen a.c:1 now"};
    std::shared_ptr<text::View> shown;
    LogLines() {
        doc.style({{0, 0}, {0, 5}}, text::Style::ansi_red);
        doc.style({{1, 5}, {1, 10}}, text::Style::link, "a.c:1");
    }
    void view(WidgetTree::ViewBuilder& vb) { shown = vb.log_view(doc).view; }
};

int pixels_near(const Frame& f, Color c, int x0, int x1, int y0, int y1, int tolerance) {
    int n = 0;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            const auto* p = f.at(x, y);
            n += std::abs(p[0] - c.r) + std::abs(p[1] - c.g) + std::abs(p[2] - c.b) < tolerance;
        }
    return n;
}

void check_log_view_colours_and_underline(float scale) {
    Rig rig;
    LogLines model;
    WidgetTree tree{model};
    const Frame f = rig.render<LogLines>(tree, scale, "log-view");
    const int s = device_scale(f);
    const Theme theme = classic_dark_theme();
    auto& v = *model.shown;
    const auto px = [&](float v_) { return static_cast<int>(v_ * static_cast<float>(s)); };
    const auto row0 = v.caret_rect({0, 0}), row1 = v.caret_rect({1, 5});

    const int red = pixels_near(f, theme.terminal[1], px(row0.origin.x.raw()), px(v.caret_rect({0, 5}).origin.x.raw()),
                                px(row0.origin.y.raw()), px(row0.origin.y.raw() + row0.extent.h.raw()), 40);
    INFO("scale " << scale << ": " << red << " red pixels");
    CHECK(red > 10);

    const int x0 = px(row1.origin.x.raw()), x1 = px(v.caret_rect({1, 10}).origin.x.raw());
    int underline_rows = 0;
    for (int y = px(row1.origin.y.raw()); y < px(row1.origin.y.raw() + row1.extent.h.raw()); ++y)
        underline_rows += pixels_near(f, theme.link, x0, x1, y, y + 1, 12) >= (x1 - x0) * 9 / 10;
    CHECK(underline_rows >= 1);
}

} // namespace

TEST_CASE("a log_view draws an ansi_red span in terminal red and underlines a link, at 1x") { check_log_view_colours_and_underline(1.f); }
TEST_CASE("a log_view draws an ansi_red span in terminal red and underlines a link, at 2x (HiDPI)") { check_log_view_colours_and_underline(2.f); }

namespace {

// A note on the second line: its ink starts right of that line's last glyph, and on that line only.
void check_line_note_after_the_text(float scale) {
    Rig rig;
    ChangedLines model;
    WidgetTree tree{model};
    const Frame plain = rig.render<ChangedLines>(tree, scale, "note-plain");
    model.doc.set_line_notes({text::LineNote{1, "x = 42"}});
    const Frame marked = rig.render<ChangedLines>(tree, scale, "note-shown");
    const int s = device_scale(marked);
    const float k = static_cast<float>(s);
    const core::Rect line = model.shown->caret_rect({1, 0});
    const core::Rect line_end = model.shown->caret_rect({1, 3});

    int left = marked.w, top = marked.h, bottom = -1, seen = 0;
    for (int y = 0; y < marked.h; ++y)
        for (int x = 0; x < marked.w; ++x)
            if (marked.differs(plain, x, y, 10)) {
                left = std::min(left, x);
                top = std::min(top, y);
                bottom = std::max(bottom, y);
                ++seen;
            }
    INFO("scale " << scale << ": note ink from column " << left << ", rows " << top << ".." << bottom);
    REQUIRE(seen > 0);
    CHECK(left > static_cast<int>(line_end.origin.x.raw() * k));
    CHECK(top >= static_cast<int>(line.origin.y.raw() * k) - s);
    CHECK(bottom <= static_cast<int>((line.origin.y.raw() + line.extent.h.raw()) * k) + s);
}

} // namespace

TEST_CASE("a line note starts right of its line's text and stays on that line, at 1x") { check_line_note_after_the_text(1.f); }
TEST_CASE("a line note starts right of its line's text and stays on that line, at 2x (HiDPI)") { check_line_note_after_the_text(2.f); }

namespace {

bool is_white(const std::uint8_t* p) { return p[0] > 235 && p[1] > 235 && p[2] > 235; }
bool is_red(const std::uint8_t* p) { return p[0] > 180 && p[1] < 110 && p[2] < 110; }

struct RedBox { int x0 = 1 << 30, x1 = -1, y0 = 1 << 30, y1 = -1; };

// The red ink in the gutter beside the second line.
RedBox gutter_red(const Frame& f, ChangedLines& model, int s) {
    const core::Rect line = model.shown->caret_rect({1, 0});
    RedBox box;
    for (int y = static_cast<int>(line.origin.y.raw() * s); y < static_cast<int>((line.origin.y.raw() + line.extent.h.raw()) * s); ++y)
        for (int x = 0; x < static_cast<int>(line.origin.x.raw() * s); ++x)
            if (is_red(f.at(x, y))) {
                box.x0 = std::min(box.x0, x); box.x1 = std::max(box.x1, x);
                box.y0 = std::min(box.y0, y); box.y1 = std::max(box.y1, y);
            }
    return box;
}

// A conditional breakpoint: a red dot with two separate white bars across it.
void check_conditional_breakpoint(float scale) {
    Rig rig;
    ChangedLines model;
    WidgetTree tree{model};
    (void)rig.render<ChangedLines>(tree, scale, "cond-plain");
    model.doc.set_gutter_marks({text::GutterMark{1, text::GutterMarkKind::breakpoint_conditional}});
    const Frame f = rig.render<ChangedLines>(tree, scale, "cond-shown");
    const int s = device_scale(f);
    const RedBox dot = gutter_red(f, model, s);
    REQUIRE(dot.x1 > dot.x0);
    int runs = 0;
    bool in_bar = false;
    for (int y = dot.y0; y <= dot.y1; ++y) {
        int white = 0;
        for (int x = dot.x0; x <= dot.x1; ++x) white += is_white(f.at(x, y));
        const bool bar = white >= 3 * s;
        if (bar && !in_bar) ++runs;
        in_bar = bar;
    }
    INFO("scale " << scale << ": dot " << dot.x0 << ".." << dot.x1 << " x " << dot.y0 << ".." << dot.y1);
    CHECK(runs == 2);
}

// A logpoint: red in all four quarters of its diamond.
void check_logpoint_diamond(float scale) {
    Rig rig;
    ChangedLines model;
    WidgetTree tree{model};
    model.doc.set_gutter_marks({text::GutterMark{1, text::GutterMarkKind::logpoint}});
    const Frame f = rig.render<ChangedLines>(tree, scale, "logpoint");
    const int s = device_scale(f);
    const RedBox d = gutter_red(f, model, s);
    REQUIRE(d.x1 > d.x0);
    const int cx = (d.x0 + d.x1) / 2, cy = (d.y0 + d.y1) / 2, reach = std::max(1, (d.x1 - d.x0) * 3 / 20);
    for (const auto& [dx, dy] : {std::pair{-1, -1}, {1, -1}, {-1, 1}, {1, 1}})
        CHECK(is_red(f.at(cx + dx * reach, cy + dy * reach)));
}

} // namespace

TEST_CASE("a conditional breakpoint shows two separate white bars in its dot, at 1x") { check_conditional_breakpoint(1.f); }
TEST_CASE("a conditional breakpoint shows two separate white bars in its dot, at 2x (HiDPI)") { check_conditional_breakpoint(2.f); }
TEST_CASE("a logpoint is a whole red diamond, at 1x") { check_logpoint_diamond(1.f); }
TEST_CASE("a logpoint is a whole red diamond, at 2x (HiDPI)") { check_logpoint_diamond(2.f); }

TEST_CASE("a backwards peer selection is tinted the same") {
    Rig rig;
    const text::PeerMark forward = second_word();
    text::PeerMark backward = forward;
    backward.selection = {forward.selection.end, forward.selection.begin};   // anchor after the caret

    const PeerFrames f = render_peer(rig, 1.f, forward);
    const PeerFrames b = render_peer(rig, 1.f, backward);
    const auto [forward_left, forward_right] = tint_extent(f, 1);
    const auto [backward_left, backward_right] = tint_extent(b, 1);
    INFO("forward [" << forward_left << ", " << forward_right << "], backwards ["
         << backward_left << ", " << backward_right << "]");
    REQUIRE(forward_right > forward_left);
    CHECK(std::abs(forward_left - backward_left) <= 2);
    CHECK(std::abs(forward_right - backward_right) <= 3);
}

// A left side bar (a dock edge's auto-hidden panels) writes its titles turned, reading upwards,
// inside the bar: the ink of a title is taller than wide, and within the bar's thickness.
namespace {
struct LeftBar {
    Field<SideBar> bar;
    void view(WidgetTree::ViewBuilder& vb) { vb.widget(bar); }
};

Frame side_bar_frame(Rig& rig, std::string title, float scale) {
    LeftBar model;
    model.bar.set({.titles = {std::move(title)}, .side = DockSide::Left});
    WidgetTree tree{model};
    std::string tag = "side-bar@" + std::to_string(static_cast<int>(scale)) + "x-" + std::to_string(rig.version);
    return rig.render<LeftBar>(tree, scale, tag.c_str());
}

void check_side_bar_title_turned(float scale) {
    Rig rig;
    Frame f = side_bar_frame(rig, "oooo", scale);
    int s = device_scale(f);
    auto differs = [&](int x, int y, int bx, int by) {
        auto *p = f.at(x, y), *b = f.at(bx, by);
        return std::abs(p[0] - b[0]) + std::abs(p[1] - b[1]) + std::abs(p[2] - b[2]) > ink_threshold;
    };
    int x0 = f.w, x1 = -1, y0 = f.h, y1 = -1;
    for (int y = 0; y < f.h; ++y)   // ink: unlike both the bar's edge and the window, on that row
        for (int x = 0; x < f.w; ++x)
            if (differs(x, y, s, y) && differs(x, y, f.w - 2, y)) {
                x0 = std::min(x0, x); x1 = std::max(x1, x);
                y0 = std::min(y0, y); y1 = std::max(y1, y);
            }
    INFO("scale " << scale << ": ink x [" << x0 << ", " << x1 << "], y [" << y0 << ", " << y1 << "]");
    REQUIRE(x1 >= x0);
    CHECK(y1 - y0 > 2 * (x1 - x0));   // turned: the word runs down the bar
    CHECK(x1 < static_cast<int>(side_bar_thickness(Theme{}) * static_cast<float>(s)) + s);
}
} // namespace

TEST_CASE("a left side bar writes its title turned, inside the bar, at 1x") { check_side_bar_title_turned(1.f); }
TEST_CASE("a left side bar writes its title turned, inside the bar, at 2x") { check_side_bar_title_turned(2.f); }

namespace {

struct WithHiddenButton {
    Field<bool> shown{false};
    Field<Button> hidden{{"Hidden"}};
    Field<Button> kept{{"Kept"}};
    void view(WidgetTree::ViewBuilder& vb) {
        vb.vstack([&] {
            vb.widget(hidden).visible(shown);
            vb.widget(kept);
        });
    }
};

struct WithoutIt {
    Field<Button> kept{{"Kept"}};
    void view(WidgetTree::ViewBuilder& vb) { vb.vstack([&] { vb.widget(kept); }); }
};

void check_hidden_widget_paints_nothing(float scale) {
    Rig rig;
    WithHiddenButton with_hidden;
    WidgetTree tree_with{with_hidden};
    WithoutIt without;
    WidgetTree tree_without{without};
    const Frame a = rig.render<WithHiddenButton>(tree_with, scale, "hidden-widget");
    const Frame b = rig.render<WithoutIt>(tree_without, scale, "no-widget");
    REQUIRE(a.w == b.w);
    REQUIRE(a.h == b.h);
    int different = 0;
    for (int y = 0; y < a.h; ++y)
        for (int x = 0; x < a.w; ++x) different += a.differs(b, x, y, 1) ? 1 : 0;
    INFO("scale " << scale << ": " << different << " pixels differ from the view without the widget");
    CHECK(different == 0);
}

} // namespace

TEST_CASE("a hidden widget paints nothing and leaves the others where they are, at 1x") { check_hidden_widget_paints_nothing(1.f); }
TEST_CASE("a hidden widget paints nothing and leaves the others where they are, at 2x (HiDPI)") { check_hidden_widget_paints_nothing(2.f); }

namespace {

// Three matches on the third line, clear of the bar that opens at the top right.
struct FindModel {
    text::Document doc{"x\nx\nab ab ab"};
    std::shared_ptr<text::Editor> editor;
    void view(WidgetTree::ViewBuilder& vb) {
        editor = vb.text_editor(doc, {.view = {.family = FontRole::Mono, .padding = 0}}).editor;
    }
};

bool close_to(const std::uint8_t* p, Color c) {
    return std::abs(p[0] - c.r) + std::abs(p[1] - c.g) + std::abs(p[2] - c.b) <= 12;
}

Color over(Color under, Color c) {
    const auto mix = [&](int u, int v) { return static_cast<std::uint8_t>((u * (255 - c.a) + v * c.a) / 255); };
    return Color::rgba(mix(under.r, c.r), mix(under.g, c.g), mix(under.b, c.b));
}

void check_find_bar_and_matches(float scale) {
    constexpr int width = 480, height = 100;
    Rig rig;
    FindModel model;
    WidgetTree tree{model};
    rig.render<FindModel>(tree, scale, "find-before", width, height);
    auto snap = tree.build_snapshot(width, height, 1000);
    const auto route = [&](const InputEvent& ev) { widget_detail::route_event(tree, snap.get(), ev); };
    const Point in_third_line{X{2}, Y{50}};
    route(MouseButton{in_third_line, buttons::left, true});
    route(MouseButton{in_third_line, buttons::left, false});
    route(KeyPress{keys::f, mods::ctrl});
    for (const char c : std::string("ab")) route(TextInput{std::string(1, c)});
    REQUIRE(model.editor->find_bar().has_value());

    const Frame f = rig.render<FindModel>(tree, scale, "find-bar", width, height);
    const int s = std::max(1, f.w / width);
    const Theme theme = classic_dark_theme();
    auto& view = model.editor->view;
    const auto row = view.caret_rect({2, 0});
    const int y = static_cast<int>((row.origin.y.raw() + row.extent.h.raw()) * static_cast<float>(s)) - 2;
    const auto* background = f.at(f.w - 4, y);
    const Color bg = Color::rgba(background[0], background[1], background[2]);
    const auto middle = [&](int column) {
        return static_cast<int>(view.caret_x({2, static_cast<std::size_t>(column)}) * static_cast<float>(s)) + s;
    };
    INFO("scale " << scale);
    CHECK(close_to(f.at(middle(0), y), over(over(bg, theme.text_match), theme.text_selection)));
    CHECK(close_to(f.at(middle(3), y), over(bg, theme.text_match)));
    CHECK(close_to(f.at(middle(6), y), over(bg, theme.text_match)));

    const Rect bar = model.editor->find_bar_rect();
    REQUIRE(bar.extent.w.raw() > 0.f);
    const auto* inside = f.at(static_cast<int>(bar.origin.x.raw()) * s + s, static_cast<int>(bar.origin.y.raw()) * s + s);
    CHECK(close_to(inside, theme.popup_bg));
}

} // namespace

TEST_CASE("the find bar is drawn, the current match shows the selection and the others the match colour, at 1x") {
    check_find_bar_and_matches(1.f);
}
TEST_CASE("the find bar is drawn, the current match shows the selection and the others the match colour, at 2x (HiDPI)") {
    check_find_bar_and_matches(2.f);
}

namespace {

struct LongQuery {
    FindModel model;
    WidgetTree tree{model};
    Rig& rig;
    static constexpr int width = 480, height = 100;
    explicit LongQuery(Rig& r) : rig(r) { rig.render<FindModel>(tree, 1.f, "find-long-before", width, height); }
    void route(const InputEvent& ev) {
        auto snap = tree.build_snapshot(width, height, ++rig.version + 5000);
        widget_detail::route_event(tree, snap.get(), ev);
    }
    void type_long() {
        route(MouseButton{Point{X{2}, Y{50}}, buttons::left, true});
        route(MouseButton{Point{X{2}, Y{50}}, buttons::left, false});
        route(KeyPress{keys::f, mods::ctrl});
        for (int i = 0; i < 60; ++i) route(TextInput{"w"});
    }
};

// The gap between the query box and the first toggle: bar background all the way down.
bool gap_is_clear(const Frame& f, const text::Editor& ed, int s, const Theme& theme) {
    const Rect q = ed.find_part_rect(text::Editor::FindPart::query);
    const int x0 = static_cast<int>((q.origin.x.raw() + q.extent.w.raw()) * static_cast<float>(s)) + s;
    const int y0 = static_cast<int>((q.origin.y.raw() + 3.f) * static_cast<float>(s));
    const int y1 = static_cast<int>((q.origin.y.raw() + q.extent.h.raw() - 3.f) * static_cast<float>(s));
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x0 + 2 * s; ++x)
            if (!close_to(f.at(x, y), theme.popup_bg)) return false;
    return true;
}

void check_long_query_stays_in_its_box(float scale) {
    Rig rig;
    LongQuery lq{rig};
    lq.type_long();
    INFO("scale " << scale);
    const Theme theme = classic_dark_theme();
    const Frame focused = rig.render<FindModel>(lq.tree, scale, "find-long-focused", LongQuery::width, LongQuery::height);
    const int s = std::max(1, focused.w / LongQuery::width);
    CHECK(gap_is_clear(focused, *lq.model.editor, s, theme));
    const Rect q = lq.model.editor->find_part_rect(text::Editor::FindPart::query);
    const int caret_x = static_cast<int>((q.origin.x.raw() + q.extent.w.raw() - 5.f) * static_cast<float>(s));
    const int mid_y = static_cast<int>((q.origin.y.raw() + q.extent.h.raw() / 2.f) * static_cast<float>(s));
    bool ink_near_the_right_end = false;
    for (int x = caret_x - 2 * s; x <= caret_x + s; ++x)
        for (int y = mid_y - 4 * s; y <= mid_y + 4 * s; ++y) ink_near_the_right_end |= close_to(focused.at(x, y), theme.text);
    CHECK(ink_near_the_right_end);   // the caret is in the box: the text scrolled

    lq.route(MouseButton{Point{X{2}, Y{50}}, buttons::left, true});   // the focus goes back to the text
    const Frame idle = rig.render<FindModel>(lq.tree, scale, "find-long-idle", LongQuery::width, LongQuery::height);
    CHECK(gap_is_clear(idle, *lq.model.editor, s, theme));
}

void check_narrow_view_keeps_the_bar_in(float scale) {
    constexpr int width = 200, height = 100;
    Rig rig;
    FindModel model;
    WidgetTree tree{model};
    rig.render<FindModel>(tree, scale, "find-narrow-before", width, height);
    auto snap = tree.build_snapshot(width, height, 2000);
    widget_detail::route_event(tree, snap.get(), MouseButton{Point{X{2}, Y{50}}, buttons::left, true});
    widget_detail::route_event(tree, snap.get(), KeyPress{keys::f, mods::ctrl});
    const Frame f = rig.render<FindModel>(tree, scale, "find-narrow", width, height);
    const int s = std::max(1, f.w / width);
    const Theme theme = classic_dark_theme();
    const Rect close = model.editor->find_part_rect(text::Editor::FindPart::close);
    const Rect bar = model.editor->find_bar_rect();
    INFO("scale " << scale);
    CHECK(close.origin.x.raw() + close.extent.w.raw() <= static_cast<float>(width) - 8.f + 0.01f);
    CHECK(bar.origin.x.raw() >= 0.f);
    const auto* button = f.at(static_cast<int>(close.origin.x.raw()) * s + 2 * s, static_cast<int>(close.origin.y.raw()) * s + 2 * s);
    CHECK(close_to(button, theme.surface_hover));
    const auto* beyond = f.at(f.w - 1, static_cast<int>(bar.origin.y.raw() + 4.f) * s);
    CHECK_FALSE(close_to(beyond, theme.popup_border));
}

} // namespace

TEST_CASE("a long query is clipped to its box and scrolled to its caret, at 1x") { check_long_query_stays_in_its_box(1.f); }
TEST_CASE("a long query is clipped to its box and scrolled to its caret, at 2x (HiDPI)") { check_long_query_stays_in_its_box(2.f); }
TEST_CASE("the bar fits a 200 px wide view, at 1x") { check_narrow_view_keeps_the_bar_in(1.f); }
TEST_CASE("the bar fits a 200 px wide view, at 2x (HiDPI)") { check_narrow_view_keeps_the_bar_in(2.f); }

namespace {

void check_replace_buttons_look_disabled_in_fuzzy(float scale) {
    constexpr int width = 480, height = 100;
    Rig rig;
    FindModel model;
    WidgetTree tree{model};
    rig.render<FindModel>(tree, scale, "find-replace-before", width, height);
    auto snap = tree.build_snapshot(width, height, 3000);
    const auto route = [&](const InputEvent& ev) { widget_detail::route_event(tree, snap.get(), ev); };
    route(MouseButton{Point{X{2}, Y{50}}, buttons::left, true});
    route(MouseButton{Point{X{2}, Y{50}}, buttons::left, false});
    route(KeyPress{keys::h, mods::ctrl});
    for (const char c : std::string("ab")) route(TextInput{std::string(1, c)});
    const Frame live = rig.render<FindModel>(tree, scale, "find-replace-live", width, height);
    const int s = std::max(1, live.w / width);
    const Theme theme = classic_dark_theme();
    const auto corner_of_replace = [&](const Frame& f) {
        const Rect r = model.editor->find_part_rect(text::Editor::FindPart::replace_one);
        return f.at(static_cast<int>((r.origin.x.raw() + 2.f) * static_cast<float>(s)), static_cast<int>((r.origin.y.raw() + 3.f) * static_cast<float>(s)));
    };
    INFO("scale " << scale);
    CHECK(close_to(corner_of_replace(live), theme.surface_hover));

    const Rect fuzzy = model.editor->find_part_rect(text::Editor::FindPart::fuzzy);
    const Point at{fuzzy.origin.x + DX{fuzzy.extent.w.raw() / 2.f}, fuzzy.origin.y + DY{fuzzy.extent.h.raw() / 2.f}};
    snap = tree.build_snapshot(width, height, 3001);
    route(MouseButton{at, buttons::left, true});
    route(MouseButton{at, buttons::left, false});
    REQUIRE(model.editor->find_bar()->options.fuzzy);
    const Frame inert = rig.render<FindModel>(tree, scale, "find-replace-fuzzy", width, height);
    CHECK(close_to(corner_of_replace(inert), theme.popup_bg));
}

} // namespace

TEST_CASE("Replace and Replace all have no button fill while fuzzy is on, at 1x") { check_replace_buttons_look_disabled_in_fuzzy(1.f); }
TEST_CASE("Replace and Replace all have no button fill while fuzzy is on, at 2x (HiDPI)") { check_replace_buttons_look_disabled_in_fuzzy(2.f); }

TEST_CASE("a bar button's tooltip is drawn after the pointer rests on it") {
    constexpr int width = 480, height = 100;
    Rig rig;
    FindModel model;
    WidgetTree tree{model};
    rig.render<FindModel>(tree, 1.f, "find-tip-before", width, height);
    auto snap = tree.build_snapshot(width, height, 4000);
    const auto route = [&](const InputEvent& ev) { widget_detail::route_event(tree, snap.get(), ev); };
    route(MouseButton{Point{X{2}, Y{50}}, buttons::left, true});
    route(MouseButton{Point{X{2}, Y{50}}, buttons::left, false});
    route(KeyPress{keys::f, mods::ctrl});
    for (const char c : std::string("ab")) route(TextInput{std::string(1, c)});
    const Frame before = rig.render<FindModel>(tree, 1.f, "find-tip-open", width, height);
    const Rect toggle = model.editor->find_part_rect(text::Editor::FindPart::case_sensitive);
    const Point at{toggle.origin.x + DX{toggle.extent.w.raw() / 2.f}, toggle.origin.y + DY{toggle.extent.h.raw() / 2.f}};
    snap = tree.build_snapshot(width, height, 4001);
    widget_detail::route_event(tree, snap.get(), MouseMove{at});
    std::this_thread::sleep_for(std::chrono::milliseconds(700));
    const Frame resting = rig.render<FindModel>(tree, 1.f, "find-tip", width, height);
    CHECK(model.editor->hover_text() == "Match case (Alt+C)");
    CHECK(resting.rgba != before.rgba);   // the tooltip is on the frame
}

namespace {

// Lanes run top-down: "alpha" over 2..6 on lane 0 (the top one), and a reference span over the
// whole x range on lane 2 (the bottom one).
struct SpanPlot {
    plot::PlotModel plot;
    SpanPlot()
    {
        plot.add_spans(plot::SpanData{std::vector<plot::Span>{{0.0, 10.0, 2, "ref"}, {2.0, 6.0, 0, "alpha"}}});
    }
    void view(WidgetTree::ViewBuilder& vb) { vb.canvas(plot); }
};

int colour_gap(const std::uint8_t* p, Color c) {
    return std::abs(p[0] - c.r) + std::abs(p[1] - c.g) + std::abs(p[2] - c.b);
}

void check_span_covers_its_range_and_lane(float scale) {
    constexpr int width = 480, height = 240;
    Rig rig;
    SpanPlot model;
    WidgetTree tree{model};
    const Theme theme = prism::classic_dark_theme();
    const Color ref_fill = plot::span_color(theme, plot::label_hash("ref"));
    const Color alpha_fill = plot::span_color(theme, plot::label_hash("alpha"));
    REQUIRE(std::abs(ref_fill.r - alpha_fill.r) + std::abs(ref_fill.g - alpha_fill.g) + std::abs(ref_fill.b - alpha_fill.b) > 40);
    Frame f = rig.render<SpanPlot>(tree, scale, scale == 1.f ? "span-plot-1x" : "span-plot-2x", width, height);
    const int s = std::max(1, f.w / width);

    const auto ref = pixels_of(f, ref_fill, s);
    const auto alpha = pixels_of(f, alpha_fill, s);
    REQUIRE(ref);
    REQUIRE(alpha);
    const float plot_w = ref->extent.w.raw();
    const float ref_top = ref->origin.y.raw(), ref_bottom = ref_top + ref->extent.h.raw();
    const float alpha_top = alpha->origin.y.raw();
    const float alpha_bottom = alpha_top + alpha->extent.h.raw();
    // Lane L's rows are [top + L * lane_h + gap, top + (L + 1) * lane_h]: lane 2 sits two lanes below lane 0.
    const float lane_h = (ref_top - alpha_top) / 2.f;
    const float gap = 3.f * lane_h - (ref_bottom - alpha_top);
    INFO("scale " << scale << ": ref x " << ref->origin.x.raw() << " w " << plot_w << " y " << ref_top
                  << " h " << ref->extent.h.raw() << "; alpha x " << alpha->origin.x.raw() << " w "
                  << alpha->extent.w.raw() << " y " << alpha->origin.y.raw() << " h " << alpha->extent.h.raw());
    CHECK(plot_w > 300.f);
    CHECK(std::abs(alpha->origin.x.raw() - (ref->origin.x.raw() + 0.2f * plot_w)) <= 1.5f);
    CHECK(std::abs(alpha->extent.w.raw() - 0.4f * plot_w) <= 1.5f);
    INFO("lane height " << lane_h << ", gap " << gap);
    CHECK(lane_h >= 19.f);   // rows of the default lane height, not stretched
    CHECK(lane_h <= 21.f);
    CHECK(std::abs((ref_bottom - alpha_bottom) - 2.f * lane_h) <= 1.5f);
    CHECK(std::abs(alpha->extent.h.raw() - ref->extent.h.raw()) <= 1.5f);
    CHECK(gap >= 1.f);
    CHECK(gap <= 3.f);

    // Label ink: nearer the label colour than the span's fill or the plot's background (glyph
    // edges are blends); counted from the plot's left edge, past the y axis' own labels.
    const Color ink = plot::text_color_on(alpha_fill);
    const auto is_ink = [&](const std::uint8_t* p) {
        return colour_gap(p, ink) < colour_gap(p, alpha_fill) && colour_gap(p, ink) < colour_gap(p, theme.canvas_bg);
    };
    const int plot_left = static_cast<int>(ref->origin.x.raw() * s);
    const int row0 = static_cast<int>(alpha->origin.y.raw() * s), row1 = static_cast<int>(alpha_bottom * s);
    const int col0 = static_cast<int>(alpha->origin.x.raw() * s);
    const int col1 = static_cast<int>((alpha->origin.x.raw() + alpha->extent.w.raw()) * s);
    int inside = 0, outside = 0;
    for (int y = row0; y < row1; ++y)
        for (int x = plot_left; x < f.w; ++x)
            if (is_ink(f.at(x, y))) (x >= col0 && x < col1 ? inside : outside) += 1;
    INFO("label ink: " << inside << " pixels inside the span, " << outside << " outside");
    CHECK(inside > 10);
    CHECK(outside == 0);
}

} // namespace

namespace {

struct FlamePlot {
    plot::PlotModel plot;
    FlamePlot()
    {
        plot::flame::Stacks stacks;
        const std::vector<std::string_view> a{"ref", "alpha"}, b{"ref", "beta"};
        stacks.add(a, 4.0);
        stacks.add(b, 6.0);
        plot.lane_order = plot::LaneOrder::BottomUp;
        plot.add_flame_graph(plot::flame::layout(stacks));
    }
    void view(WidgetTree::ViewBuilder& vb) { vb.canvas(plot); }
};

void check_flame_graph_stands_on_its_root(float scale) {
    constexpr int width = 480, height = 240;
    Rig rig;
    FlamePlot model;
    WidgetTree tree{model};
    const Theme theme = prism::classic_dark_theme();
    const Frame f = rig.render<FlamePlot>(tree, scale, scale == 1.f ? "flame-plot-1x" : "flame-plot-2x", width, height);
    const int s = std::max(1, f.w / width);
    const Color root_fill = plot::span_color(theme, plot::label_hash("ref"));
    const Color left_fill = plot::span_color(theme, plot::label_hash("alpha"));
    const Color right_fill = plot::span_color(theme, plot::label_hash("beta"));
    const auto apart = [](Color a, Color b) { return std::abs(a.r - b.r) + std::abs(a.g - b.g) + std::abs(a.b - b.b) > 40; };
    REQUIRE(apart(root_fill, left_fill));
    REQUIRE(apart(root_fill, right_fill));
    REQUIRE(apart(left_fill, right_fill));
    const auto root = pixels_of(f, root_fill, s);
    const auto left = pixels_of(f, left_fill, s);
    const auto right = pixels_of(f, right_fill, s);
    REQUIRE(root);
    REQUIRE(left);
    REQUIRE(right);
    const float w = root->extent.w.raw();
    INFO("root w " << w << ", left x " << left->origin.x.raw() << " w " << left->extent.w.raw()
                   << ", right x " << right->origin.x.raw() << " w " << right->extent.w.raw());
    CHECK(left->origin.y.raw() + left->extent.h.raw() <= root->origin.y.raw() + 1.5f);   // above the root
    CHECK(std::abs(left->origin.x.raw() - root->origin.x.raw()) <= 1.5f);
    CHECK(std::abs(left->extent.w.raw() - 0.4f * w) <= 1.5f);
    CHECK(std::abs(right->origin.x.raw() - (left->origin.x.raw() + left->extent.w.raw())) <= 2.5f);
    CHECK(std::abs(right->extent.w.raw() - 0.6f * w) <= 1.5f);
}

} // namespace

TEST_CASE("a flame graph stands its children on the root, widths by weight, at 1x") { check_flame_graph_stands_on_its_root(1.f); }
TEST_CASE("a flame graph stands its children on the root, widths by weight, at 2x (HiDPI)") { check_flame_graph_stands_on_its_root(2.f); }

namespace {

// Two cells side by side, the map's two ends: row 0 (x 0..1) black, row 1 (x 1..2) white.
struct GridPlot {
    plot::PlotModel plot;
    explicit GridPlot(bool bar)
    {
        plot.add_grid(plot::EvenGrid{.row_count = 2, .bin_count = 1, .values = {0.f, 1.f}},
                      {.map = plot::ColorMap::Grey, .scale = {.range = std::pair{0.f, 1.f}}, .color_bar = bar});
    }
    void view(WidgetTree::ViewBuilder& vb) { vb.canvas(plot); }
};

// The columns of row `y` (frame pixels) near colour `c`, from x0 to x1.
std::pair<int, int> run_of(const Frame& f, int y, int x0, int x1, Color c) {
    int first = -1, last = -1;
    for (int x = x0; x < x1; ++x)
        if (near_color(f.at(x, y), c)) {
            if (first < 0) first = x;
            last = x;
        }
    return {first, last};
}

void check_grid_paints_its_halves(float scale) {
    constexpr int width = 480, height = 240;
    Rig rig;
    GridPlot with_bar{true}, without_bar{false};
    WidgetTree bar_tree{with_bar}, plain_tree{without_bar};
    const std::string tag = scale == 1.f ? "1x" : "2x";
    const Frame f = rig.render<GridPlot>(bar_tree, scale, ("grid-plot-bar-" + tag).c_str(), width, height);
    const Frame plain = rig.render<GridPlot>(plain_tree, scale, ("grid-plot-plain-" + tag).c_str(), width, height);
    const int s = std::max(1, f.w / width);
    const Rect bounds{Point{X{0}, Y{0}}, Size{Width{float(width)}, Height{float(height)}}};
    const auto map = with_bar.plot.mapping(bounds, &rig.measurer);
    const auto plain_map = without_bar.plot.mapping(bounds, &rig.measurer);
    const Color black = Color::rgba(0, 0, 0), white = Color::rgba(255, 255, 255);

    // Each cell fills exactly its half of the plot, on every row; the edge a pixel at most (blended).
    const float left = map.left().raw() * s, right = map.right().raw() * s, mid = (left + right) / 2.f;
    for (float fy : {0.1f, 0.5f, 0.9f}) {
        const int y = int((map.top().raw() + fy * map.plot_area.extent.h.raw()) * s);
        const auto [b0, b1] = run_of(f, y, int(left) - 3, int(right) + 2, black);
        const auto [w0, w1] = run_of(f, y, int(left) - 3, int(right) + 2, white);
        INFO("scale " << scale << " row " << y << ": plot [" << left << ", " << right << "), black [" << b0 << ", "
                      << b1 << "], white [" << w0 << ", " << w1 << "]");
        CHECK(std::abs(b0 - left) <= 1.5f * s);
        CHECK(std::abs(b1 + 1 - mid) <= 1.5f * s);
        CHECK(std::abs(w0 - mid) <= 1.5f * s);
        CHECK(std::abs(w1 + 1 - right) <= 1.5f * s);
    }

    // The colour bar sits right of the plot, which is narrower by the bar's room.
    const float room = with_bar.plot.right_margin(&rig.measurer).raw();
    INFO("plot right " << map.right().raw() << " without a bar " << plain_map.right().raw() << ", bar room " << room);
    CHECK(room > 30.f);
    CHECK(plain_map.right().raw() - map.right().raw() == doctest::Approx(room - plot::margin_right.raw()));
    // The bar's top is the map's high end (white), its bottom the low end (black): bright pixels
    // just under its top edge, right of the plot, and none there without a bar.
    const auto bright = [](const Frame& fr, int y, int x0) {
        int n = 0;
        for (int x = x0; x < fr.w; ++x) n += fr.at(x, y)[0] > 200 && fr.at(x, y)[1] > 200 ? 1 : 0;
        return n;
    };
    const int bar_y = int((map.top().raw() + 3.f) * s);
    CHECK(bright(f, bar_y, int(right) + 2) >= 8 * s);
    CHECK(bright(plain, bar_y, int(plain_map.right().raw() * s) + 2) == 0);
}

} // namespace

namespace {

// A spectrum line panel over a waterfall (frequency on x, newest row on top) with a colour bar.
struct WaterfallGroup {
    plot::PlotGroup group;
    std::shared_ptr<plot::LiveGrid> rows = std::make_shared<plot::LiveGrid>(128, 120, 1.0, -64.0, 1.0);
    WaterfallGroup()
    {
        auto& spectrum = group.add_plot("dB");
        std::vector<double> xs, ys;
        std::vector<float> row(128);
        for (int i = 0; i < 160; ++i) {
            for (int b = 0; b < 128; ++b) {
                const double carrier = std::exp(-0.5 * std::pow((b - 40 - 0.2 * i) / 2.0, 2.0));
                const double burst = (i / 20) % 2 == 0 ? std::exp(-0.5 * std::pow((b - 90) / 6.0, 2.0)) : 0.0;
                row[size_t(b)] = float(-80.0 + 60.0 * carrier + 30.0 * burst + 4.0 * std::sin(b * 1.7 + i * 0.9));
            }
            rows->push(row, double(i));
        }
        rows->drain();
        for (int b = 0; b < 128; ++b) {
            xs.push_back(-64.0 + b + 0.5);
            ys.push_back(row[size_t(b)]);
        }
        spectrum.add_series(plot::XYData{xs, ys}, plot::SeriesStyle{});
        auto& waterfall = group.add_plot("time");
        waterfall.add_grid(rows, {.map = plot::ColorMap::Inferno, .scale = {.kind = plot::ValueScale::Log, .already_db = true},
                                  .orientation = plot::GridOrientation::FrequencyX});
    }
    void view(WidgetTree::ViewBuilder& vb) { group.view(vb); }
};

} // namespace

// The look of a waterfall in a group (PRISM_PIXEL_DUMP to see it): the waterfall's image ends
// where the line panel's plot does, its colour bar beside it.
TEST_CASE("a waterfall under a line panel shares its right edge, its colour bar in the margin") {
    constexpr int width = 480, height = 360;
    Rig rig;
    WaterfallGroup model;
    WidgetTree tree{model};
    const Frame f = rig.render<WaterfallGroup>(tree, 1.f, "waterfall-group-1x", width, height);
    // The plots' frames: the line panel's rightmost border pixel is its right edge; the waterfall
    // has a border pixel there too, then its colour bar's outline 8 px further.
    const Color border = prism::classic_dark_theme().border;
    const auto border_at = [&](int x, int y0, int y1) {
        for (int y = y0; y < y1; ++y)
            if (colour_gap(f.at(x, y), border) < 6) return true;
        return false;
    };
    int line_end = -1;
    for (int x = width / 2; x < width; ++x)
        if (border_at(x, 30, height / 3)) line_end = x;
    INFO("line panel's plot ends at " << line_end);
    CHECK(line_end > width / 2);
    CHECK(line_end < width - 40);   // the panel shares the waterfall's colour bar room
    CHECK(border_at(line_end, height / 2 + 20, height - 60));
    CHECK(border_at(line_end + 9, height / 2 + 20, height - 60));
    CHECK_FALSE(border_at(line_end + 4, height / 2 + 20, height - 60));
}

TEST_CASE("a grid paints its two cells in exactly its two halves, beside its colour bar, at 1x") { check_grid_paints_its_halves(1.f); }
TEST_CASE("a grid paints its two cells in exactly its two halves, beside its colour bar, at 2x (HiDPI)") { check_grid_paints_its_halves(2.f); }

TEST_CASE("a span covers exactly its x range and its lane's rows, its label inside it, at 1x") { check_span_covers_its_range_and_lane(1.f); }
TEST_CASE("a span covers exactly its x range and its lane's rows, its label inside it, at 2x (HiDPI)") { check_span_covers_its_range_and_lane(2.f); }

namespace {

// A pixel in the text column, right of any text, in the middle of block k's row.
const std::uint8_t* blank_in_row(const Frame& f, const core::Rect& row, int s) {
    return f.at(f.w - 8 * s, static_cast<int>((row.origin.y.raw() + 0.5f * row.extent.h.raw()) * static_cast<float>(s)));
}

void check_tinted_line(float scale) {
    Rig rig;
    ChangedLines model;
    WidgetTree tree{model};
    const std::vector<text::LineChange> added{text::LineChange{1, 1, text::LineChangeKind::added}};
    const Frame plain = rig.render<ChangedLines>(tree, scale, "tint-plain");
    model.doc.set_line_changes(added);
    const Frame bar_only = rig.render<ChangedLines>(tree, scale, "tint-bar-only");
    model.doc.set_line_changes(added, true);
    const Frame tinted = rig.render<ChangedLines>(tree, scale, "tint-on");
    const int s = device_scale(tinted);
    const core::Rect row = model.shown->caret_rect({1, 0});
    const core::Rect other = model.shown->caret_rect({0, 0});
    INFO("scale " << scale);
    CHECK(model.doc.line_changes_tinted());
    CHECK_FALSE(bar_only.differs(plain, tinted.w - 8 * s,
                                 static_cast<int>((row.origin.y.raw() + 0.5f * row.extent.h.raw()) * static_cast<float>(s)), 3));
    const auto* t = blank_in_row(tinted, row, s);
    const auto* p = blank_in_row(plain, row, s);
    CHECK(t[1] > p[1] + 3);                                   // greener than before
    CHECK(t[1] - p[1] > t[0] - p[0]);
    CHECK(std::abs(t[1] - p[1]) < 60);                        // pale, not the bar's solid colour
    const auto* o = blank_in_row(tinted, other, s);
    const auto* op = blank_in_row(plain, other, s);
    CHECK(std::abs(o[1] - op[1]) <= 1);                       // an unchanged line keeps its background
}

void check_tinted_lines_meet(float scale) {
    Rig rig;
    ChangedLines model;
    WidgetTree tree{model};
    model.doc.set_line_changes({text::LineChange{0, 4, text::LineChangeKind::added}}, true);
    const Frame f = rig.render<ChangedLines>(tree, scale, "tint-four");
    const int s = device_scale(f);
    const auto y_of = [&](std::size_t block) { return static_cast<int>(model.shown->caret_rect({block, 0}).origin.y.raw() * static_cast<float>(s)); };
    INFO("scale " << scale);
    const int x = f.w / 2;   // right of the text, left of the scrollbar
    const auto* first = f.at(x, y_of(0) + 2 * s);
    int other = 0;
    for (int y = y_of(0) + 2 * s; y < std::min(f.h, y_of(3)); ++y) other += std::abs(f.at(x, y)[1] - first[1]) > 1;
    CHECK(other == 0);   // neither a gap nor an overlap between two rows
}

void check_header_row_not_tinted(float scale) {
    Rig rig;
    ChangedLines model;
    WidgetTree tree{model};
    const std::vector<text::LineChange> added{text::LineChange{1, 1, text::LineChangeKind::added}};
    model.doc.set_phantom_lines({text::PhantomLine{1, text::PhantomKind::header, {"Accept"}, 1}});
    model.doc.set_line_changes(added);
    const Frame plain = rig.render<ChangedLines>(tree, scale, "header-plain");
    model.doc.set_line_changes(added, true);
    const Frame tinted = rig.render<ChangedLines>(tree, scale, "header-tinted");
    const int s = device_scale(tinted);
    const core::Rect text_row = model.shown->caret_rect({1, 0});
    const core::Rect header_row{core::Point{text_row.origin.x, core::Y{text_row.origin.y.raw() - text_row.extent.h.raw()}},
                                text_row.extent};
    INFO("scale " << scale);
    CHECK(blank_in_row(tinted, text_row, s)[1] > blank_in_row(plain, text_row, s)[1] + 3);   // the changed line is tinted
    CHECK(std::abs(blank_in_row(tinted, header_row, s)[1] - blank_in_row(plain, header_row, s)[1]) <= 1);
}

void check_removed_phantom_row(float scale) {
    Rig rig;
    ChangedLines model;
    WidgetTree tree{model};
    const Frame plain = rig.render<ChangedLines>(tree, scale, "phantom-plain");
    const core::Rect before = model.shown->caret_rect({2, 0});
    model.doc.set_phantom_lines({text::PhantomLine{2, text::PhantomKind::removed, {"gone"}, 1}});
    const Frame with = rig.render<ChangedLines>(tree, scale, "phantom-removed");
    const int s = device_scale(with);
    const core::Rect after = model.shown->caret_rect({2, 0});
    const float line_h = model.shown->caret_rect({1, 0}).extent.h.raw();
    INFO("scale " << scale);
    CHECK(after.origin.y.raw() - before.origin.y.raw() >= line_h - 1.f);
    const int y0 = static_cast<int>(before.origin.y.raw() * static_cast<float>(s)) + s;
    const int y1 = static_cast<int>(after.origin.y.raw() * static_cast<float>(s)) - s;
    int reddish = 0;
    for (int y = y0; y < y1; ++y)
        for (int x = 0; x < with.w; ++x) {
            const auto* px = with.at(x, y);
            reddish += px[0] > px[1] + 10 && px[0] > px[2] + 10;
        }
    CHECK(reddish > with.w * (y1 - y0) / 2);   // the ground of the row
    CHECK(pixels_near(with, classic_dark_theme().text_muted, 0, with.w, y0, y1, 90) > 0);   // its text
    int changed_above = 0;
    for (int y = 0; y < y0 - s; ++y)
        for (int x = 0; x < with.w; ++x) changed_above += with.differs(plain, x, y, 10);
    CHECK(changed_above == 0);                                // lines above it did not move
}

} // namespace

TEST_CASE("a tinted added line has a background, an untinted one has none, at 1x") { check_tinted_line(1.f); }
TEST_CASE("a tinted added line has a background, an untinted one has none, at 2x (HiDPI)") { check_tinted_line(2.f); }
TEST_CASE("tinted lines meet without a seam, at 1x") { check_tinted_lines_meet(1.f); }
TEST_CASE("tinted lines meet without a seam, at 1.5x") { check_tinted_lines_meet(1.5f); }
TEST_CASE("a header row above a tinted line is not tinted, at 1x") { check_header_row_not_tinted(1.f); }
TEST_CASE("a header row above a tinted line is not tinted, at 2x (HiDPI)") { check_header_row_not_tinted(2.f); }
TEST_CASE("a removed phantom row is drawn between two real lines, at 1x") { check_removed_phantom_row(1.f); }
TEST_CASE("a removed phantom row is drawn between two real lines, at 2x (HiDPI)") { check_removed_phantom_row(2.f); }

