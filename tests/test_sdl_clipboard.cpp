// What a paste reads from SDL's clipboard: text first, else a picture.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/backends/sdl_clipboard.hpp>

#include <SDL3/SDL.h>

#include <cstdint>
#include <string>
#include <vector>

using namespace prism;

namespace {

struct Video {
    Video() { REQUIRE(SDL_Init(SDL_INIT_VIDEO)); }
    ~Video() { SDL_Quit(); }
};

const void* bytes_of(void* data, const char*, std::size_t* size) {
    const auto& bytes = *static_cast<std::vector<std::uint8_t>*>(data);
    *size = bytes.size();
    return bytes.data();
}

void copy(const char* mime, std::vector<std::uint8_t>& bytes) {
    REQUIRE(SDL_SetClipboardData(bytes_of, nullptr, &bytes, &mime, 1));
}

std::vector<std::uint8_t> small_bmp() {
    std::vector<std::uint8_t> bytes(4096);
    SDL_Surface* s = SDL_CreateSurface(3, 2, SDL_PIXELFORMAT_RGB24);
    SDL_IOStream* io = SDL_IOFromMem(bytes.data(), bytes.size());
    REQUIRE(SDL_SaveBMP_IO(s, io, false));
    bytes.resize(static_cast<std::size_t>(SDL_TellIO(io)));
    SDL_CloseIO(io);
    SDL_DestroySurface(s);
    return bytes;
}

} // namespace

TEST_CASE("an empty clipboard pastes nothing") {
    Video video;
    SDL_ClearClipboardData();
    CHECK_FALSE(backends::read_sdl_clipboard());
}

TEST_CASE("text is pasted as text") {
    Video video;
    SDL_SetClipboardText("abc");
    const auto pasted = backends::read_sdl_clipboard();
    REQUIRE(pasted);
    CHECK(std::get<input::Paste>(*pasted).text == "abc");
}

TEST_CASE("a picture is pasted as the file it is") {
    Video video;
    std::vector<std::uint8_t> file{1, 2, 0, 3};
    copy("image/jpeg", file);
    const auto pasted = backends::read_sdl_clipboard();
    REQUIRE(pasted);
    CHECK(std::get<input::PasteImage>(*pasted).mime == "image/jpeg");
    CHECK(std::get<input::PasteImage>(*pasted).data == file);
    SDL_ClearClipboardData();
}

TEST_CASE("a bitmap, all Windows offers, is pasted as a PNG; a broken one is not pasted") {
    Video video;
    auto bmp = small_bmp();
    copy("image/bmp", bmp);
    const auto pasted = backends::read_sdl_clipboard();
    REQUIRE(pasted);
    const auto& image = std::get<input::PasteImage>(*pasted);
    CHECK(image.mime == "image/png");
    REQUIRE(image.data.size() > 24);
    CHECK(image.data[1] == 'P');
    CHECK(image.data[19] == 3);   // the width, then the height, in the PNG's header
    CHECK(image.data[23] == 2);
    std::vector<std::uint8_t> broken{'B', 'M', 0};
    copy("image/bmp", broken);
    CHECK_FALSE(backends::read_sdl_clipboard());
    SDL_ClearClipboardData();
}

TEST_CASE("a small bitmap that says it is huge is not pasted") {
    Video video;
    auto bmp = small_bmp();
    const auto claim = [&](std::size_t at, std::int32_t value) {
        for (std::size_t i = 0; i < 4; ++i) bmp[at + i] = static_cast<std::uint8_t>(value >> (8 * i));
    };
    claim(18, 23'200);   // width, height: 4 bytes a pixel overflows 32 bits
    claim(22, -23'200);  // negative: rows top to bottom
    copy("image/bmp", bmp);
    CHECK_FALSE(backends::read_sdl_clipboard());
    SDL_ClearClipboardData();
}

TEST_CASE("a text/uri-list gives the paths of its local files") {
    CHECK(backends::paths_of_uri_list("file:///tmp/a%20b.png\r\n# a comment\r\nfile://localhost/home/x.md\r\n"
                                      "https://example.org/y\r\nfile://other/z\r\nfile:///C:/w.txt\r\n")
          == std::vector<std::string>{"/tmp/a b.png", "/home/x.md", "C:/w.txt"});
    CHECK(backends::paths_of_uri_list("file:///a:b\r\nfile:///C:") == std::vector<std::string>{"/a:b", "/C:"});
    CHECK(backends::paths_of_uri_list("").empty());
    CHECK(backends::paths_of_uri_list("file:///bad%00").empty());   // a NUL in a path: left out
}

TEST_CASE("files copied in a file manager are pasted with their paths, and the clipboard's text") {
    Video video;
    const char* mimes[] = {"text/uri-list", "text/plain;charset=utf-8"};
    struct Copied { std::string list = "file:///tmp/a.png\r\n", text = "a.png"; } copied;
    REQUIRE(SDL_SetClipboardData([](void* data, const char* mime, std::size_t* size) -> const void* {
        const auto& c = *static_cast<Copied*>(data);
        const std::string& s = std::string_view{mime} == "text/uri-list" ? c.list : c.text;
        *size = s.size();
        return s.data();
    }, nullptr, &copied, mimes, 2));
    const auto pasted = backends::read_sdl_clipboard();
    REQUIRE(pasted);
    const auto& paste = std::get<input::Paste>(*pasted);
    CHECK(paste.paths == std::vector<std::string>{"/tmp/a.png"});
    CHECK(paste.text == "a.png");
}
