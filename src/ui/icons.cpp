#include <prism/ui/icons.hpp>

#include <algorithm>
#include <string>

namespace prism::ui::icons {

namespace {

constexpr std::string_view page = "\uF15B", build = "\uF0AD", settings_file = "\uE615", git = "\uE702", licence = "\uF0A3",
    python = "\uE606", c = "\uE61E", cpp = "\uE61D", c_header = "\uF0FD", markdown_file = "\uE73E", text = "\uF0F6",
    javascript = "\uE60C", yaml = "\uE6A8", html = "\uE60E", shell = "\uF489", image = "\uF1C5", packed = "\uF1C6";

// Whole names beat the ending: meson_options.txt is not a plain text.
constexpr Named by_name[] = {
    {"meson.build", build}, {"meson.options", build}, {"meson_options.txt", build}, {"cmakelists.txt", "\uE794"},
    {"dockerfile", "\uF308"}, {".gitignore", git}, {".gitattributes", git}, {".gitmodules", git},
    {"license", licence}, {"copying", licence},
};

constexpr Named by_ending[] = {
    {".py", python}, {".pyi", python}, {".pyx", python}, {".ipynb", "\uE678"},
    {".c", c}, {".cc", cpp}, {".cpp", cpp}, {".cxx", cpp}, {".ixx", cpp},
    {".h", c_header}, {".hh", c_header}, {".hpp", c_header}, {".hxx", c_header},
    {".md", markdown_file}, {".markdown", markdown_file}, {".txt", text}, {".rst", text},
    {".json", "\uE60B"}, {".toml", "\uE6B2"}, {".yml", yaml}, {".yaml", yaml},
    {".ini", settings_file}, {".cfg", settings_file}, {".conf", settings_file}, {".wrap", settings_file},
    {".sh", shell}, {".bash", shell}, {".zsh", shell}, {".js", javascript}, {".mjs", javascript}, {".ts", "\uE628"},
    {".html", html}, {".htm", html}, {".css", "\uE614"}, {".rs", "\uE7A8"}, {".go", "\uE627"},
    {".png", image}, {".jpg", image}, {".jpeg", image}, {".gif", image}, {".svg", image}, {".bmp", image}, {".pdf", "\uF1C1"},
    {".zip", packed}, {".gz", packed}, {".xz", packed}, {".bz2", packed}, {".zst", packed}, {".tar", packed}, {".lock", "\uF023"},
};

std::string_view find(std::span<const Named> among, std::string_view name) {
    const auto it = std::ranges::find(among, name, &Named::name);
    return it == among.end() ? std::string_view{} : it->glyph;
}

std::string lowered(std::string_view name) {
    std::string out{name};
    std::ranges::transform(out, out.begin(), [](char ch) { return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch - 'A' + 'a') : ch; });
    return out;
}

} // namespace

std::string_view for_file(std::string_view name) {
    const std::string low = lowered(name);
    if (const auto whole = find(by_name, low); !whole.empty()) return whole;
    const auto dot = low.rfind('.');
    const auto ending = dot == std::string::npos ? std::string_view{} : find(by_ending, std::string_view{low}.substr(dot));
    return ending.empty() ? page : ending;
}

} // namespace prism::ui::icons
