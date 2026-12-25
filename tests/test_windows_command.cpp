// src/io/windows_command.hpp: what Windows is told to start a program, checked on every system.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include "../src/io/windows_command.hpp"

#include <string>
#include <vector>

using namespace prism::io::windows_command;
using namespace std::string_literals;
using Texts = std::vector<std::u16string>;

namespace {
constexpr const char16_t* tool = u"C:\\a b\\tool.exe";

// The start of the line, up to the arguments, taken off.
std::u16string arguments_of(const Texts& arguments) {
    const auto line = command_line(tool, arguments);
    const std::u16string start = u"\"C:\\a b\\tool.exe\"";
    REQUIRE(line.starts_with(start));
    return line.substr(start.size());
}

std::u16string batch_arguments_of(const Texts& arguments) {
    const auto line = batch_command_line(u"C:\\a b\\run.cmd", arguments);
    const std::u16string start = u"cmd.exe /e:ON /v:OFF /d /c \"\"C:\\a b\\run.cmd\"";
    REQUIRE(line);
    REQUIRE(line->starts_with(start));
    REQUIRE(line->ends_with(u"\""));
    return line->substr(start.size(), line->size() - start.size() - 1);
}
} // namespace

TEST_CASE("UTF-8 becomes UTF-16, and what is not UTF-8 or holds a NUL is refused") {
    CHECK(utf16("a\u00e9\u20ac") == u"a\u00e9\u20ac");
    CHECK(utf16("\U0001F600") == u"\U0001F600");
    CHECK(utf16("") == u"");
    CHECK_FALSE(utf16("\xff"));
    CHECK_FALSE(utf16("a\0b"s));
}

TEST_CASE("an argument reaches the program as it is") {
    CHECK(arguments_of({}) == u"");
    CHECK(arguments_of({u"plain", u"C:\\dir\\"}) == u" plain C:\\dir\\");
    CHECK(arguments_of({u""}) == u" \"\"");
    CHECK(arguments_of({u"two words"}) == u" \"two words\"");
    CHECK(arguments_of({u"say \"hi\""}) == u" \"say \\\"hi\\\"\"");
    CHECK(arguments_of({u"end \\"}) == u" \"end \\\\\"");
    CHECK(arguments_of({u"a\\\\\"b"}) == u" \"a\\\\\\\\\\\"b\"");
    CHECK(arguments_of({u"a\\b c"}) == u" \"a\\b c\"");
}

TEST_CASE("a batch file's arguments start no other command") {
    CHECK(batch_arguments_of({u"plain", u"--name", u"\u00e9"}) == u" plain --name \u00e9");
    CHECK(batch_arguments_of({u"a&calc"}) == u" \"a&calc\"");
    CHECK(batch_arguments_of({u"\"&calc"}) == u" \"\"\"&calc\"");
    CHECK(batch_arguments_of({u"\\\"&calc"}) == u" \"\\\\\"\"&calc\"");
    CHECK(batch_arguments_of({u"%PATH%"}) == u" \"%%cd:~,%PATH%%cd:~,%\"");
    CHECK(batch_arguments_of({u"a^b"}) == u" \"a^b\"");
    CHECK(batch_arguments_of({u"C:\\dir\\"}) == u" \"C:\\dir\\\\\"");
    CHECK(batch_arguments_of({u""}) == u" \"\"");
}

TEST_CASE("what cannot be said safely to cmd.exe is refused") {
    CHECK_FALSE(batch_command_line(u"C:\\run.cmd", {u"a\ncalc"}));
    CHECK_FALSE(batch_command_line(u"C:\\run.cmd", {u"a\rcalc"}));
    CHECK_FALSE(batch_command_line(u"C:\\%PATH%\\run.cmd", {}));
    CHECK_FALSE(batch_command_line(u"C:\\a^b\\run.cmd", {}));
    CHECK_FALSE(batch_command_line(u"C:\\a\"b\\run.cmd", {}));
}

TEST_CASE("a batch file is known by its name as Windows reads it") {
    CHECK(is_batch_file(u"C:\\x.bat"));
    CHECK(is_batch_file(u"C:\\x.CMD"));
    CHECK(is_batch_file(u"C:\\x.bat. ."));
    CHECK_FALSE(is_batch_file(u"C:\\x.exe"));
    CHECK_FALSE(is_batch_file(u"C:\\x.bat\\tool"));
    CHECK_FALSE(is_batch_file(u"bat"));
}

TEST_CASE("a bare name is looked up in PATH only, and with the extensions that can start") {
    CHECK(program_files(u"tool", u"C:\\project", u"C:\\one;D:\\two\\", u".JS;.EXE;.cmd") ==
          Texts{u"C:\\one\\tool.EXE", u"C:\\one\\tool.cmd", u"D:\\two\\tool.EXE", u"D:\\two\\tool.cmd"});
    CHECK(program_files(u"tool.exe", u"", u"C:\\one", u".EXE") == Texts{u"C:\\one\\tool.exe", u"C:\\one\\tool.exe.EXE"});
    CHECK(program_files(u"python3.12", u"", u"C:\\one", u".EXE") == Texts{u"C:\\one\\python3.12", u"C:\\one\\python3.12.EXE"});
}

TEST_CASE("a folder of PATH that depends on the current one is passed over") {
    CHECK(program_files(u"tool", u"C:\\project", u".;;bin;\\rooted;\"C:\\a b\";\\\\server\\share", u".EXE") ==
          Texts{u"C:\\a b\\tool.EXE", u"\\\\server\\share\\tool.EXE"});
    CHECK(program_files(u"tool", u"C:\\project", u"", u".EXE").empty());
    CHECK(program_files(u"", u"C:\\project", u"C:\\one", u".EXE").empty());
}

TEST_CASE("a name with a folder in it starts from the program's folder") {
    CHECK(program_files(u"bin/tool.exe", u"C:\\project", u"C:\\one", u".EXE").front() == u"C:\\project\\bin\\tool.exe");
    CHECK(program_files(u".\\tool", u"", u"C:\\one", u".EXE") == Texts{u".\\tool.EXE"});
    CHECK(program_files(u"D:/x/tool.exe", u"C:\\project", u"", u".EXE").front() == u"D:\\x\\tool.exe");
}

TEST_CASE("without PATHEXT the usual extensions serve") {
    CHECK(program_files(u"tool", u"", u"C:\\one", u"") ==
          Texts{u"C:\\one\\tool.COM", u"C:\\one\\tool.EXE", u"C:\\one\\tool.BAT", u"C:\\one\\tool.CMD"});
}

TEST_CASE("variables are added, or take the place of one of the same name in any case") {
    const auto own = u"=C:=C:\\here\0Path=C:\\old\0zed=1\0\0"s;
    const auto made = environment_with(own, {{u"PATH", u"C:\\new"}, {u"Name", u"a=b"}});
    CHECK(made == u"=C:=C:\\here\0Name=a=b\0Path=C:\\new\0zed=1\0\0"s);
    CHECK(variable(made, u"path") == u"C:\\new");
    CHECK(variable(made, u"NAME") == u"a=b");
    CHECK(variable(made, u"none") == u"");
}

TEST_CASE("an empty environment still ends with two NULs") {
    CHECK(environment_with(u"\0\0"s, {}) == u"\0\0"s);
    CHECK(environment_with(u"", {}) == u"\0\0"s);
}
