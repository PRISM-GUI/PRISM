#pragma once

#include <prism/render/draw_list.hpp>
#include <prism/render/text_bitmap.hpp>
#include <prism/ui/text_bidi.hpp>

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

typedef struct TTF_Font TTF_Font;

namespace prism::backends {

// The UI font and the mono font, each a fallback of the other (mono through a copy, see open()): Noto Sans lacks
// the geometric symbols (password dot, dropdown arrow, check mark) and the Nerd Font icons, which
// the mono font has. SDL_ttf does not resize fallbacks with their primary, so both fonts always
// share one size. One instance per thread: a TTF_Font must not be used by two threads.
// Script fonts found next to the UI font (Noto Sans Hebrew and Arabic, Noto Emoji, bundled) are fallbacks of
// both, so right-to-left text and signs draw real letters; they are resized with the others too. So is the font of
// emoji in their colours (render/picture_letters.hpp).
// simplify: a string mixing fonts (e.g. "abc●") baselines each glyph on its own font's ascent,
// about 1 px apart at UI sizes; PRISM draws its symbols as separate text commands.
class SdlFontSet {
public:
    SdlFontSet() = default;
    ~SdlFontSet() { close(); }
    SdlFontSet(const SdlFontSet&) = delete;
    SdlFontSet& operator=(const SdlFontSet&) = delete;

    // Opens whatever it can; returns false only if neither font opened. Needs TTF_Init(). `symbols_path`: a last
    // fallback, for what an application's own fonts lack: the bundled mono font, which has the icons.
    // `chosen_mono`: the user's font for the mono role, `mono_path` then only filling in for what it lacks.
    bool open(const char* ui_path, const char* mono_path, float size, const char* symbols_path = nullptr,
              const char* chosen_mono = nullptr);
    // Safe after TTF_Quit() (then the fonts are leaked, not closed: closing would crash).
    void close();

    // The font for `style` at `px_size` (falls back to the other family's font if one failed to
    // open); nullptr if none opened. A bold or italic face opens on first use: the real face if
    // its file sits beside the regular one (NotoSans-Bold.ttf beside NotoSans-Regular.ttf), else
    // the regular file drawn bold or slanted by SDL_ttf. It has its regular face's fallbacks.
    TTF_Font* get(render::FontStyle style, float px_size);

    // The style whose widths are those of `style`: a face drawn slanted has the steps of the upright one, but SDL_ttf adds
    // to a width what sticks out of its last letter, at the caret and before the next word.
    render::FontStyle measured_as(render::FontStyle style);

    // `text` as the fonts know it, to measure or draw: its emoji under the code points of their pictures. The first text
    // with a Chinese, Japanese or Korean letter opens the system's fonts for them (cjk_fonts()), as further fallbacks.
    std::string ready(std::string_view text);

    // `text` in `color` at `px_size`, coverage in alpha (what a GPU renderer uploads and tints).
    std::optional<render::TextBitmap> rasterize(std::string_view text, float px_size, render::FontStyle style,
                                                core::Color color = core::Color::rgba(255, 255, 255));

    // File names of the script fallbacks, looked for in the UI font's folder.
    static constexpr std::array<const char*, 3> script_font_files{"NotoSansHebrew-Regular.ttf", "NotoSansArabic-Regular.ttf",
                                                                  "NotoEmoji-Regular.ttf"};
    static constexpr const char* picture_font_file = "PrismEmoji-Color.ttf";   // beside them

private:
    void open_script_fallbacks(const char* beside, float size);
    TTF_Font* add_fallback(const char* path, float size, int face = 0);
    TTF_Font* open_extra(const char* path, float size, int face = 0);   // a fallback-only font, kept in extra_
    TTF_Font* styled(render::FontStyle style);
    int baseline_shift(TTF_Font* primary, std::string_view run) const;
    std::optional<render::TextBitmap> rasterize_bidi(TTF_Font* font, std::string_view text,
                                                     const std::vector<ui::BidiRun>& runs, core::Color color);

    TTF_Font* ui_ = nullptr;
    TTF_Font* mono_ = nullptr;
    std::vector<TTF_Font*> extra_;   // fallbacks only: a copy of the UI font, the script fonts
    TTF_Font* chosen_ = nullptr;       // in extra_: the user's mono font
    TTF_Font* ui_copy_ = nullptr;      // in extra_: the UI font again, without fallbacks of its own
    std::vector<TTF_Font*> scripts_;   // in extra_: Hebrew, Arabic, emoji, the symbols, then the system's
    TTF_Font* pictures_ = nullptr;     // in scripts_: the emoji
    std::array<TTF_Font*, 16> styled_{};   // in extra_: bold and italic faces, by FontStyle::key()
    std::array<bool, 16> slanted_{};       // no real italic face was found for it
    std::string ui_path_, mono_path_, chosen_path_;
    float size_ = 0.f;
    bool cjk_ready_ = false;
};

} // namespace prism::backends
