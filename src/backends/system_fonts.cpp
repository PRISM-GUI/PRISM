#include <prism/backends/system_fonts.hpp>

#include <SDL3_ttf/SDL_ttf.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <map>
#include <memory>
#include <optional>
#include <string_view>

namespace prism::backends {

namespace {
namespace fs = std::filesystem;

struct TtfSession {   // counted by SDL_ttf: the running backend's stays
    TtfSession() { TTF_Init(); }
    ~TtfSession() { TTF_Quit(); }
};

using Font = std::unique_ptr<TTF_Font, decltype(&TTF_CloseFont)>;
Font open_font(const std::string& path) { return {TTF_OpenFont(path.c_str(), 12.f), &TTF_CloseFont}; }

fs::path in_env(const char* variable, const char* below) {
    const char* base = std::getenv(variable);
    return base && *base ? fs::path{base} / below : fs::path{};
}

std::vector<fs::path> font_folders() {
#if defined(_WIN32)
    return {in_env("WINDIR", "Fonts"), in_env("LOCALAPPDATA", "Microsoft/Windows/Fonts")};
#elif defined(__APPLE__)
    return {"/System/Library/Fonts", "/Library/Fonts", in_env("HOME", "Library/Fonts")};
#else
    return {"/usr/share/fonts", "/usr/local/share/fonts", in_env("HOME", ".fonts"), in_env("HOME", ".local/share/fonts"),
            in_env("XDG_DATA_HOME", "fonts")};
#endif
}

bool has_font_extension(const fs::path& file) {
    std::string e = file.extension().string();
    std::ranges::transform(e, e.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
    return e == ".ttf" || e == ".otf" || e == ".ttc";
}

std::vector<fs::path> font_files(const fs::path& folder) {
    std::vector<fs::path> out;
    std::error_code ec;
    fs::recursive_directory_iterator at{folder, fs::directory_options::skip_permission_denied, ec};
    for (; !ec && at != fs::recursive_directory_iterator{}; at.increment(ec))
        if (has_font_extension(at->path())) out.push_back(at->path());
    return out;
}

// Measured, not TTF_FontIsFixedWidth: a font patched with icons (Nerd Fonts) no longer says it is.
bool is_fixed_width(TTF_Font* font) {
    const auto advance = [font](Uint32 letter) {
        int wide = 0;
        return TTF_FontHasGlyph(font, letter) && TTF_GetGlyphMetrics(font, letter, nullptr, nullptr, nullptr, nullptr, &wide) ? wide : 0;
    };
    return advance('i') > 0 && advance('i') == advance('M') && advance('.') == advance('W');
}

// How close to the plain weight a face's style is, 0 the closest; none for a bold, light or slanted one.
std::optional<std::size_t> plainness(std::string_view style) {
    constexpr std::array<std::string_view, 7> plain{"Regular", "Book", "Roman", "Normal", "Text", "Retina", "Medium"};
    const auto it = std::ranges::find(plain, style);
    return it == plain.end() ? std::nullopt : std::optional{static_cast<std::size_t>(it - plain.begin())};
}
} // namespace

bool is_font(const std::string& path) {
    TtfSession session;
    return open_font(path) != nullptr;
}

std::vector<FontFamily> mono_fonts_in(const std::vector<fs::path>& folders) {
    struct Face {
        std::size_t plainness;
        std::string path;
    };
    TtfSession session;
    std::map<std::string, Face> best;
    for (const auto& folder : folders)
        for (const auto& file : font_files(folder)) {
            const Font font = open_font(file.string());
            if (!font || !is_fixed_width(font.get())) continue;
            const char* family = TTF_GetFontFamilyName(font.get());
            const char* style = TTF_GetFontStyleName(font.get());
            const auto rank = family && style ? plainness(style) : std::nullopt;
            if (!rank) continue;
            const auto [it, added] = best.try_emplace(family, Face{*rank, file.string()});
            if (!added && *rank < it->second.plainness) it->second = {*rank, file.string()};
        }
    std::vector<FontFamily> out;
    for (auto& [name, face] : best) out.push_back({name, std::move(face.path)});
    return out;
}

std::vector<FontFamily> mono_fonts() { return mono_fonts_in(font_folders()); }

} // namespace prism::backends
