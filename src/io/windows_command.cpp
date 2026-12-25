#include "windows_command.hpp"

#include <prism/core/utf8.hpp>

#include <algorithm>
#include <array>

namespace prism::io::windows_command {
namespace {

using namespace std::string_view_literals;

// simplify: ASCII letters only; Windows compares the others' cases too, which no variable's or
// extension's name needs.
char16_t upper(char16_t c) { return c >= u'a' && c <= u'z' ? static_cast<char16_t>(c - u'a' + u'A') : c; }

std::u16string upper(std::u16string_view text) {
    std::u16string out{text};
    std::ranges::transform(out, out.begin(), [](char16_t c) { return upper(c); });
    return out;
}

struct IgnoringCase {
    bool operator()(const std::u16string& a, const std::u16string& b) const { return upper(a) < upper(b); }
};
using Variables = std::map<std::u16string, std::u16string, IgnoringCase>;

// The current folder of each drive is kept in variables named `=C:`: the first `=` is the name's own.
std::size_t end_of_name(std::u16string_view entry) { return entry.find(u'=', 1); }

template <typename F>
void each_entry(std::u16string_view block, F&& f) {
    while (!block.empty() && block.front() != u'\0') {
        const auto end = std::min(block.find(u'\0'), block.size());
        if (const auto entry = block.substr(0, end); end_of_name(entry) != entry.npos) f(entry);
        block.remove_prefix(std::min(end + 1, block.size()));
    }
}

std::vector<std::u16string_view> parts(std::u16string_view list) {
    std::vector<std::u16string_view> out;
    while (!list.empty()) {
        const auto end = std::min(list.find(u';'), list.size());
        if (end > 0) out.push_back(list.substr(0, end));
        list.remove_prefix(std::min(end + 1, list.size()));
    }
    return out;
}

bool is_separator(char16_t c) { return c == u'\\' || c == u'/'; }

bool is_absolute(std::u16string_view path) {
    const bool drive = path.size() > 2 && path[1] == u':' && is_separator(path[2]);
    const bool share = path.size() > 1 && is_separator(path[0]) && is_separator(path[1]);
    return drive || share;
}

std::u16string joined(std::u16string_view folder, std::u16string_view name) {
    std::u16string out{folder};
    if (!out.empty() && !is_separator(out.back())) out += u'\\';
    return out += name;
}

// Opening a file, Windows drops the dots and blanks its name ends with.
std::u16string_view without_dropped_end(std::u16string_view file) {
    return file.substr(0, file.find_last_not_of(u". "sv) + 1);
}

std::u16string_view extension_of(std::u16string_view file) {
    const auto name = file.substr(file.find_last_of(u"\\/:"sv) + 1);
    const auto dot = name.rfind(u'.');
    return dot == name.npos ? std::u16string_view{} : name.substr(dot);
}

// PATHEXT also names scripts that CreateProcessW cannot start (.js, .vbs, .py).
std::vector<std::u16string> startable(std::u16string_view extensions) {
    static constexpr std::array known{u".COM"sv, u".EXE"sv, u".BAT"sv, u".CMD"sv};
    std::vector<std::u16string> out;
    for (const auto part : parts(extensions))
        if (std::ranges::contains(known, std::u16string_view{upper(part)})) out.emplace_back(part);
    if (out.empty()) out.assign(known.begin(), known.end());
    return out;
}

std::u16string without_quotes(std::u16string_view folder) {
    std::u16string out{folder};
    std::erase(out, u'"');
    return out;
}

std::vector<std::u16string> places_of(std::u16string_view program, std::u16string_view folder, std::u16string_view path) {
    if (is_absolute(program)) return {std::u16string{program}};
    if (program.find_first_of(u"\\/"sv) != program.npos) return {joined(folder, program)};
    std::vector<std::u16string> out;
    for (const auto part : parts(path))
        if (const auto place = without_quotes(part); is_absolute(place)) out.push_back(joined(place, program));
    return out;
}

// A backslash is an ordinary letter except before a quote: there each counts double.
void add_quoted(std::u16string& line, std::u16string_view text, std::u16string_view quote) {
    std::size_t backslashes = 0;
    line += u'"';
    for (const char16_t c : text) {
        if (c == u'"') {
            line.append(backslashes, u'\\');
            line += quote;
        } else {
            line += c;
        }
        backslashes = c == u'\\' ? backslashes + 1 : 0;
    }
    line.append(backslashes, u'\\');
    line += u'"';
}

void add_argument(std::u16string& line, std::u16string_view argument) {
    const bool plain = !argument.empty() && argument.find_first_of(u" \t\n\v\""sv) == argument.npos;
    if (plain) line += argument;
    else add_quoted(line, argument, u"\\\""sv);
}

bool plain_for_cmd(char16_t c) {
    const bool letter = (c >= u'0' && c <= u'9') || (upper(c) >= u'A' && upper(c) <= u'Z');
    return letter || c >= 0xA0 || u"#$*+-./:?@\\_"sv.contains(c);
}

// %cd:~,% is always empty: with it in between, cmd.exe sees no variable's name between two percents.
std::u16string without_variables(std::u16string_view text) {
    std::u16string out;
    for (const char16_t c : text) {
        if (c == u'%') out += u"%%cd:~,"sv;
        out += c;
    }
    return out;
}

void add_batch_argument(std::u16string& line, std::u16string_view argument) {
    const bool plain = !argument.empty() && argument.back() != u'\\' && std::ranges::all_of(argument, plain_for_cmd);
    if (plain) line += argument;
    else add_quoted(line, without_variables(argument), u"\"\""sv);
}

} // namespace

std::optional<std::u16string> utf16(std::string_view utf8) {
    namespace text = prism::core::utf8;
    if (text::sanitize(utf8) != utf8) return std::nullopt;
    std::u16string out;
    for (std::size_t i = 0; i < utf8.size(); i = text::next(utf8, i)) {
        const char32_t c = text::code_point(utf8, i);
        if (c < 0x10000) {
            out += static_cast<char16_t>(c);
        } else {
            out += static_cast<char16_t>(0xD800 + ((c - 0x10000) >> 10));
            out += static_cast<char16_t>(0xDC00 + ((c - 0x10000) & 0x3FF));
        }
    }
    return out;
}

std::vector<std::u16string> program_files(std::u16string_view program, std::u16string_view folder,
                                          std::u16string_view path, std::u16string_view extensions) {
    const bool complete = !extension_of(program).empty();
    const auto endings = startable(extensions);
    std::vector<std::u16string> out;
    if (program.empty()) return out;
    for (auto& place : places_of(program, folder, path)) {
        std::ranges::replace(place, u'/', u'\\');
        if (complete) out.push_back(place);
        for (const auto& ending : endings) out.push_back(place + ending);
    }
    return out;
}

bool is_batch_file(std::u16string_view file) {
    const auto extension = upper(extension_of(without_dropped_end(file)));
    return extension == u".BAT"sv || extension == u".CMD"sv;
}

std::u16string command_line(std::u16string_view file, const std::vector<std::u16string>& arguments) {
    std::u16string line = u"\"" + std::u16string{file} + u"\"";   // in a program's name nothing is escaped
    for (const auto& argument : arguments) add_argument(line += u' ', argument);
    return line;
}

// The rules are those Rust's standard library came to after CVE-2024-24576:
// https://github.com/rust-lang/rust/blob/master/library/std/src/sys/args/windows.rs
std::optional<std::u16string> batch_command_line(std::u16string_view file, const std::vector<std::u16string>& arguments) {
    if (file.empty() || file.back() == u'\\' || file.find_first_of(u"\"%^"sv) != file.npos) return std::nullopt;
    std::u16string line = u"cmd.exe /e:ON /v:OFF /d /c \"\"" + std::u16string{file} + u"\"";
    for (const auto& argument : arguments) {
        if (argument.find_first_of(u"\r\n"sv) != argument.npos) return std::nullopt;
        add_batch_argument(line += u' ', argument);
    }
    return line += u'"';
}

std::u16string variable(std::u16string_view block, std::u16string_view name) {
    std::u16string out;
    each_entry(block, [&](std::u16string_view entry) {
        const auto end = end_of_name(entry);
        if (upper(entry.substr(0, end)) == upper(name)) out = entry.substr(end + 1);
    });
    return out;
}

// Sorted by name, as CreateProcessW wants it.
std::u16string environment_with(std::u16string_view block, const std::map<std::u16string, std::u16string>& added) {
    Variables all;
    each_entry(block, [&](std::u16string_view entry) {
        const auto end = end_of_name(entry);
        all.insert_or_assign(std::u16string{entry.substr(0, end)}, std::u16string{entry.substr(end + 1)});
    });
    for (const auto& [name, value] : added) all.insert_or_assign(name, value);
    std::u16string out;
    for (const auto& [name, value] : all) out += name + u'=' + value + u'\0';
    if (out.empty()) out += u'\0';
    return out += u'\0';
}

} // namespace prism::io::windows_command
