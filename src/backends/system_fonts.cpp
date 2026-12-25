#include <prism/backends/system_fonts.hpp>

#include <SDL3_ttf/SDL_ttf.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <map>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>

namespace prism::backends {

namespace {
namespace fs = std::filesystem;

struct TtfSession {   // counted by SDL_ttf: the running backend's stays
    TtfSession() { TTF_Init(); }
    ~TtfSession() { TTF_Quit(); }
};

using Font = std::unique_ptr<TTF_Font, decltype(&TTF_CloseFont)>;
Font open_font(const std::string& path) { return {TTF_OpenFont(path.c_str(), 12.f), &TTF_CloseFont}; }

// As SDL wants it; path::string() throws on Windows for a name its code page has no letters for.
std::string in_utf8(const fs::path& path) {
    const auto text = path.u8string();
    return {text.begin(), text.end()};
}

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

// Best first. A variable font opens in its thinnest weight: its regular one is asked for by the number of that instance.
constexpr std::array<std::pair<std::string_view, int>, 18> cjk_files{{
    {"NotoSansCJK-Regular.ttc", 0}, {"NotoSansCJKsc-Regular.otf", 0}, {"NotoSansCJKjp-Regular.otf", 0}, {"SourceHanSans.ttc", 0},
    {"SourceHanSansSC-Regular.otf", 0}, {"NotoSansCJK-VF.ttc", 4 << 16}, {"NotoSansMonoCJK-VF.ttc", 4 << 16},
    {"wqy-microhei.ttc", 0}, {"wqy-zenhei.ttc", 0}, {"DroidSansFallbackFull.ttf", 0}, {"DroidSansFallback.ttf", 0},
    {"Hiragino Sans GB.ttc", 0}, {"AppleSDGothicNeo.ttc", 0}, {"Arial Unicode.ttf", 0},
    {"msyh.ttc", 0}, {"YuGothM.ttc", 0}, {"malgun.ttf", 0}, {"NanumGothic.ttf", 0},
}};
constexpr std::size_t most_cjk_fonts = 3;   // one of each language where no font has the three
} // namespace

std::vector<FontFace> cjk_fonts_in(const std::vector<fs::path>& folders) {
    std::map<std::size_t, FontFace> found;   // by rank
    for (const auto& folder : folders)
        for (const auto& file : font_files(folder)) {
            const auto known = std::ranges::find(cjk_files, in_utf8(file.filename()), &std::pair<std::string_view, int>::first);
            if (known != cjk_files.end())
                found.try_emplace(static_cast<std::size_t>(known - cjk_files.begin()), FontFace{in_utf8(file), known->second});
        }
    std::vector<FontFace> out;
    for (auto& [rank, face] : found)
        if (out.size() < most_cjk_fonts) out.push_back(std::move(face));
    return out;
}

const std::vector<FontFace>& cjk_fonts() {
    static const std::vector<FontFace> found = cjk_fonts_in(font_folders());
    return found;
}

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
            const Font font = open_font(in_utf8(file));
            if (!font || !is_fixed_width(font.get())) continue;
            const char* family = TTF_GetFontFamilyName(font.get());
            const char* style = TTF_GetFontStyleName(font.get());
            const auto rank = family && style ? plainness(style) : std::nullopt;
            if (!rank) continue;
            const auto [it, added] = best.try_emplace(family, Face{*rank, in_utf8(file)});
            if (!added && *rank < it->second.plainness) it->second = {*rank, in_utf8(file)};
        }
    std::vector<FontFamily> out;
    for (auto& [name, face] : best) out.push_back({name, std::move(face.path)});
    return out;
}

std::vector<FontFamily> mono_fonts() { return mono_fonts_in(font_folders()); }

} // namespace prism::backends
