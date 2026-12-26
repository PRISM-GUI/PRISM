#include <prism/backends/sdl_font_set.hpp>
#include <prism/backends/system_fonts.hpp>
#include <prism/core/utf8.hpp>
#include <prism/render/picture_letters.hpp>
#include <prism/ui/text_bidi.hpp>

#include <SDL3/SDL.h>
#include <cstdint>
#include <cstring>

#include <SDL3_ttf/SDL_ttf.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string_view>
#include <vector>

namespace prism::backends {

bool SdlFontSet::open(const char* ui_path, const char* mono_path, float size, const char* symbols_path,
                      const char* chosen_mono) {
    close();
    ui_path_ = ui_path ? ui_path : "";
    mono_path_ = mono_path ? mono_path : "";
    if (ui_path) ui_ = TTF_OpenFont(ui_path, size);
    bool same_file = ui_path && mono_path && std::string_view{ui_path} == mono_path;
    if (mono_path && !same_file) mono_ = TTF_OpenFont(mono_path, size);   // else ui_ serves both
    // Subpixel positioning: glyph advances keep their fraction instead of being rounded to whole
    // pixels at each size. The renderer rasterizes at size x device scale while widgets measure
    // at the point size; with whole-pixel advances the two disagreed by ~6% at 2x.
    for (TTF_Font* f : {ui_, mono_})
        if (f) TTF_SetFontHinting(f, TTF_HINTING_LIGHT_SUBPIXEL);
    if (ui_ && mono_) {
        // Each falls back on the other, but mono gets its own copy of the UI font: a fallback
        // loop (ui -> mono -> ui) sends SDL_ttf's resize walk around it forever when it starts
        // from a third font, as the script fallbacks do (UpdateFontText only stops at its start).
        TTF_AddFallbackFont(ui_, mono_);
        ui_copy_ = open_extra(ui_path, size);
        if (ui_copy_) TTF_AddFallbackFont(mono_, ui_copy_);
    }
    if (chosen_mono) chosen_ = open_extra(chosen_mono, size);
    chosen_path_ = chosen_ ? chosen_mono : "";
    if (TTF_Font* rest = mono_ ? mono_ : ui_; chosen_ && rest) TTF_AddFallbackFont(chosen_, rest);
    open_script_fallbacks(ui_path ? ui_path : mono_path, size);
    if (symbols_path && mono_path_ != symbols_path) add_fallback(symbols_path, size);
    size_ = size;
    return ui_ || mono_;
}

void SdlFontSet::open_script_fallbacks(const char* beside, float size) {
    if (!beside) return;
    auto dir = std::filesystem::path(beside).parent_path();
    for (const char* name : script_font_files) {
        auto path = (dir / name).string();
        if (std::filesystem::is_regular_file(path)) add_fallback(path.c_str(), size);
    }
    if (auto path = (dir / picture_font_file).string(); std::filesystem::is_regular_file(path)) pictures_ = add_fallback(path.c_str(), size);
}

TTF_Font* SdlFontSet::add_fallback(const char* path, float size, int face) {
    TTF_Font* f = open_extra(path, size, face);
    if (!f) return nullptr;
    for (TTF_Font* primary : {ui_, mono_, chosen_})
        if (primary) TTF_AddFallbackFont(primary, f);
    for (TTF_Font* face_open : styled_)
        if (face_open) TTF_AddFallbackFont(face_open, f);
    scripts_.push_back(f);
    return f;
}

namespace {
// Kanji, kana, hangul, their punctuation and full-width forms.
bool is_cjk(Uint32 c) {
    return (c >= 0x1100 && c < 0x1200) || (c >= 0x2E80 && c < 0xA4D0) || (c >= 0xA960 && c < 0xA980) || (c >= 0xAC00 && c < 0xD800) ||
           (c >= 0xF900 && c < 0xFB00) || (c >= 0xFE30 && c < 0xFE50) || (c >= 0xFF00 && c < 0xFFF0) || (c >= 0x20000 && c < 0x40000);
}

bool has_cjk(std::string_view text) {
    if (std::ranges::none_of(text, [](char c) { return static_cast<unsigned char>(c) >= 0xE1; })) return false;
    for (std::size_t i = 0; i < text.size(); i = core::utf8::next(text, i))   // not SDL_StepUTF8: a zero byte stops it for ever
        if (is_cjk(core::utf8::code_point(text, i))) return true;
    return false;
}
} // namespace

std::string SdlFontSet::ready(std::string_view text) {
    if (!cjk_ready_ && (ui_ || mono_) && has_cjk(text)) {
        cjk_ready_ = true;
        for (const FontFace& font : cjk_fonts()) add_fallback(font.path.c_str(), size_, font.face);
    }
    if (!pictures_) return std::string{text};
    return render::with_picture_codes(text, [](void* font, char32_t c) { return TTF_FontHasGlyph(static_cast<TTF_Font*>(font), c); }, pictures_);
}

TTF_Font* SdlFontSet::open_extra(const char* path, float size, int face) {
    const SDL_PropertiesID how = SDL_CreateProperties();
    SDL_SetStringProperty(how, TTF_PROP_FONT_CREATE_FILENAME_STRING, path);
    SDL_SetFloatProperty(how, TTF_PROP_FONT_CREATE_SIZE_FLOAT, size);
    SDL_SetNumberProperty(how, TTF_PROP_FONT_CREATE_FACE_NUMBER, face);
    TTF_Font* f = TTF_OpenFontWithProperties(how);
    SDL_DestroyProperties(how);
    if (!f) return nullptr;
    TTF_SetFontHinting(f, TTF_HINTING_LIGHT_SUBPIXEL);
    extra_.push_back(f);
    return f;
}

void SdlFontSet::close() {
    if (TTF_WasInit() > 0) {
        if (ui_) TTF_CloseFont(ui_);
        if (mono_) TTF_CloseFont(mono_);
        for (TTF_Font* f : extra_) TTF_CloseFont(f);
    }
    ui_ = mono_ = ui_copy_ = chosen_ = pictures_ = nullptr;
    extra_.clear();
    scripts_.clear();
    styled_.fill(nullptr);
    slanted_.fill(false);
    cjk_ready_ = false;
}

TTF_Font* SdlFontSet::get(render::FontStyle style, float px_size) {
    TTF_Font* wanted = style.family == render::FontRole::Ui ? ui_ : chosen_ ? chosen_ : mono_;
    TTF_Font* font = wanted ? wanted : (ui_ ? ui_ : mono_);
    if (font && std::abs(size_ - px_size) > 0.01f) {
        if (ui_) TTF_SetFontSize(ui_, px_size);      // both: each is the other's fallback
        if (mono_) TTF_SetFontSize(mono_, px_size);
        for (TTF_Font* f : extra_) TTF_SetFontSize(f, px_size);
        size_ = px_size;
    }
    if (font && (style.bold || style.italic))
        if (TTF_Font* face = styled(style)) return face;
    return font;
}

namespace {
// The file of a styled face beside the regular one ("NotoSans-Regular.ttf" -> "NotoSans-Bold.ttf"),
// if it is there. A Nerd Font's may be those of the font it was made from ("JetBrainsMono-Bold.ttf").
std::optional<std::string> real_face(const std::string& regular, render::FontStyle style) {
    const auto at = regular.rfind("-Regular");
    if (at == std::string::npos) return std::nullopt;
    const char* name = style.bold && style.italic ? "-BoldItalic" : style.bold ? "-Bold" : "-Italic";
    const std::string family = regular.substr(0, at), end = regular.substr(at + 8);
    if (std::string path = family + name + end; std::filesystem::is_regular_file(path)) return path;
    constexpr std::string_view nerd = "NerdFont";
    if (!family.ends_with(nerd)) return std::nullopt;
    std::string path = family.substr(0, family.size() - nerd.size()) + name + end;
    return std::filesystem::is_regular_file(path) ? std::optional{std::move(path)} : std::nullopt;
}
} // namespace

render::FontStyle SdlFontSet::measured_as(render::FontStyle style) {
    if (style.italic && styled(style) && slanted_[style.key()]) style.italic = false;
    return style;
}

TTF_Font* SdlFontSet::styled(render::FontStyle style) {
    TTF_Font*& slot = styled_[style.key()];
    if (slot) return slot;
    const bool mono = style.family == render::FontRole::Mono && !mono_path_.empty();
    const bool chosen = style.family == render::FontRole::Mono && chosen_;
    const std::string& regular = chosen ? chosen_path_ : mono || ui_path_.empty() ? mono_path_ : ui_path_;
    const auto real = real_face(regular, style);
    TTF_Font* face = open_extra(real ? real->c_str() : regular.c_str(), size_);
    if (!face) return nullptr;
    slanted_[style.key()] = !real && style.italic;
    if (!real)
        TTF_SetFontStyle(face, (style.bold ? TTF_STYLE_BOLD : 0) | (style.italic ? TTF_STYLE_ITALIC : 0));
    // The regular face's fallbacks, so symbols and other scripts still draw (in their regular face).
    if (TTF_Font* other = mono && !chosen && !real ? ui_copy_ : mono_) TTF_AddFallbackFont(face, other);
    for (TTF_Font* script : scripts_) TTF_AddFallbackFont(face, script);
    return slot = face;
}

namespace {
// One string in one direction, as SDL_ttf draws it.
std::optional<render::TextBitmap> rasterize_run(TTF_Font* font, std::string_view text, core::Color color) {
    SDL_Surface* raw = TTF_RenderText_Blended(font, text.data(), text.size(), SDL_Color{color.r, color.g, color.b, 255});
    if (!raw) return std::nullopt;
    SDL_Surface* rgba = SDL_ConvertSurface(raw, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(raw);
    if (!rgba) return std::nullopt;
    render::TextBitmap out{rgba->w, rgba->h, {}};
    out.rgba.resize(static_cast<size_t>(rgba->w) * rgba->h * 4);
    for (int y = 0; y < rgba->h; ++y)
        std::memcpy(&out.rgba[static_cast<size_t>(y) * rgba->w * 4],
                    static_cast<const std::uint8_t*>(rgba->pixels) + static_cast<size_t>(y) * rgba->pitch,
                    static_cast<size_t>(rgba->w) * 4);
    SDL_DestroySurface(rgba);
    return out;
}

// A run SDL_ttf draws nothing for (only spaces): blank, but as wide as measured, so the runs
// after it stay where the caret math puts them.
render::TextBitmap blank_run(TTF_Font* font, std::string_view text) {
    int w = 0, h = 0;
    TTF_GetStringSize(font, text.data(), text.size(), &w, &h);
    return {w, h, std::vector<std::uint8_t>(static_cast<size_t>(w) * h * 4, 0)};
}

// A run's bitmap and how far down to draw it so its baseline meets the line's.
struct Piece {
    render::TextBitmap bitmap;
    int dy = 0;   // negative: raised (its top rows, empty space above the font's ascent, are cut)
};

// Pieces side by side, left to right; the line's top is the first font's top.
render::TextBitmap concat(const std::vector<Piece>& pieces) {
    render::TextBitmap out{0, 0, {}};
    for (const auto& p : pieces) {
        out.width += p.bitmap.width;
        out.height = std::max(out.height, p.dy + p.bitmap.height);
    }
    out.rgba.assign(static_cast<size_t>(out.width) * out.height * 4, 0);
    int x = 0;
    for (const auto& p : pieces) {
        for (int y = std::max(0, -p.dy); y < p.bitmap.height; ++y)
            std::memcpy(&out.rgba[(static_cast<size_t>(y + p.dy) * out.width + x) * 4],
                        &p.bitmap.rgba[static_cast<size_t>(y) * p.bitmap.width * 4],
                        static_cast<size_t>(p.bitmap.width) * 4);
        x += p.bitmap.width;
    }
    return out;
}

// The first character of `run` that is not a space (spaces come from any font).
Uint32 first_letter(std::string_view run) {
    for (std::size_t i = 0; i < run.size(); i = core::utf8::next(run, i))
        if (const Uint32 cp = core::utf8::code_point(run, i); cp != ' ' && cp != '\t') return cp;
    return 0;
}
} // namespace

// SDL_ttf puts each glyph on the ascent of the font it came from: a run drawn by a fallback with
// a larger ascent (Noto Sans Arabic) sits lower in its bitmap. Its piece moves up by the difference.
// Only the script fonts and the UI copy are asked: they have no fallbacks, so "has the glyph" is
// about them alone (asked of ui_ or mono_, SDL_ttf answers for their fallbacks too).
int SdlFontSet::baseline_shift(TTF_Font* primary, std::string_view run) const {
    Uint32 cp = first_letter(run);
    if (cp == 0 || (ui_copy_ && TTF_FontHasGlyph(ui_copy_, cp))) return 0;
    for (TTF_Font* f : scripts_)
        if (TTF_FontHasGlyph(f, cp)) return TTF_GetFontAscent(primary) - TTF_GetFontAscent(f);
    return 0;
}

// Mixed-direction text: each run shaped in its own direction, the runs in visual order (UAX #9),
// as ui::caret_x_at() expects them, on one baseline.
std::optional<render::TextBitmap> SdlFontSet::rasterize_bidi(TTF_Font* font, std::string_view text,
                                                             const std::vector<ui::BidiRun>& runs, core::Color color) {
    std::vector<Piece> pieces;
    for (const auto& r : runs) {
        TTF_SetFontDirection(font, r.rtl ? TTF_DIRECTION_RTL : TTF_DIRECTION_LTR);
        auto run = text.substr(r.begin, r.end - r.begin);
        pieces.push_back({rasterize_run(font, run, color).value_or(blank_run(font, run)), baseline_shift(font, run)});
    }
    TTF_SetFontDirection(font, TTF_DIRECTION_INVALID);   // back to HarfBuzz's guess
    return concat(pieces);
}

std::optional<render::TextBitmap> SdlFontSet::rasterize(std::string_view text, float px_size, render::FontStyle style,
                                                        core::Color color) {
    const std::string letters = ready(text);
    TTF_Font* font = get(style, px_size);
    if (!font || letters.empty()) return std::nullopt;
    auto runs = ui::bidi_runs(letters);
    return ui::is_plain_ltr(runs) ? rasterize_run(font, letters, color) : rasterize_bidi(font, letters, runs, color);
}

} // namespace prism::backends
