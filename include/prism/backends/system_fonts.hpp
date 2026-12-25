#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace prism::backends {

// A font family and the file of its regular face.
struct FontFamily {
    std::string name;   // "Fira Code"
    std::string path;
    bool operator==(const FontFamily&) const = default;
};

// The fixed-width families installed for this user and this machine, by name: what an app offers for its editor
// (AppContext::set_mono_font). Opens every font file: call it from a worker thread.
// simplify: the first face of a collection (.ttc) only, and no fontconfig aliases ("Monospace").
std::vector<FontFamily> mono_fonts();
// The same, of these folders and what is in them.
std::vector<FontFamily> mono_fonts_in(const std::vector<std::filesystem::path>& folders);

// Where to read letters no bundled font has: a file, and which of its faces.
struct FontFace {
    std::string path;
    int face = 0;
    bool operator==(const FontFace&) const = default;
};

// This machine's Chinese, Japanese and Korean fonts, which are too large to bundle; looked for once, by their files' names.
const std::vector<FontFace>& cjk_fonts();
// The same, of these folders and what is in them.
std::vector<FontFace> cjk_fonts_in(const std::vector<std::filesystem::path>& folders);

// Whether the file is a font text can be drawn with.
bool is_font(const std::string& path);

} // namespace prism::backends
