#pragma once
// What CreateProcessW is told, as plain text: no windows.h, so that it is tested on every system.
// Everything is UTF-16, as Windows' own strings, which need not be valid text.
#include <expected>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace prism::io::windows_command {

// Nothing for text that is not UTF-8, or that holds a NUL: Windows would stop reading there.
std::optional<std::u16string> utf16(std::string_view utf8);

// The files `program` may name, in the order to try them. A bare name is looked up in PATH's folders
// (`path`), never in the current one, which Windows would try first: it is often someone else's
// project. One with a folder in it starts from `folder`. `extensions` is PATHEXT.
std::vector<std::u16string> program_files(std::u16string_view program, std::u16string_view folder,
                                          std::u16string_view path, std::u16string_view extensions);

bool is_batch_file(std::u16string_view file);

// `file` and its arguments, for a program that splits its line as CommandLineToArgvW does.
std::u16string command_line(std::u16string_view file, const std::vector<std::u16string>& arguments);

// The line of the cmd.exe that runs a batch file. cmd.exe reads it by rules of its own, where an
// argument could start another command: nothing for what cannot be said to it safely.
std::optional<std::u16string> batch_command_line(std::u16string_view file, const std::vector<std::u16string>& arguments);

// The value a name has in an environment block; Windows does not tell `Path` from `PATH`.
std::u16string variable(std::u16string_view block, std::u16string_view name);

// `block`, what GetEnvironmentStringsW gives with its last NUL, with `added` in it.
std::u16string environment_with(std::u16string_view block, const std::map<std::u16string, std::u16string>& added);

} // namespace prism::io::windows_command
