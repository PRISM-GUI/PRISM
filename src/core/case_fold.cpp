#include <prism/core/case_fold.hpp>

#include <algorithm>
#include <array>
#include <cstdint>

namespace prism::core {

namespace {
// The capitals first, first + step, ... up to last, each `offset` before its small letter.
struct Capitals {
    std::uint16_t first, last;
    std::uint8_t step, offset;
};

constexpr std::array capitals{
    Capitals{0x00C0, 0x00D6, 1, 32}, Capitals{0x00D8, 0x00DE, 1, 32}, Capitals{0x0100, 0x012E, 2, 1},
    Capitals{0x0132, 0x0136, 2, 1},  Capitals{0x0139, 0x0147, 2, 1},  Capitals{0x014A, 0x0176, 2, 1},
    Capitals{0x0179, 0x017D, 2, 1},  Capitals{0x01A0, 0x01A4, 2, 1},  Capitals{0x01AF, 0x01AF, 1, 1},  Capitals{0x01CD, 0x01DB, 2, 1},  Capitals{0x01DE, 0x01EE, 2, 1},
    Capitals{0x01F8, 0x021E, 2, 1},  Capitals{0x0222, 0x0232, 2, 1},  Capitals{0x0386, 0x0386, 1, 38},
    Capitals{0x0388, 0x038A, 1, 37}, Capitals{0x038C, 0x038C, 1, 64}, Capitals{0x038E, 0x038F, 1, 63},
    Capitals{0x0391, 0x03A1, 1, 32}, Capitals{0x03A3, 0x03AB, 1, 32}, Capitals{0x03C2, 0x03C2, 1, 1},   // the final sigma
    Capitals{0x0400, 0x040F, 1, 80}, Capitals{0x0410, 0x042F, 1, 32}, Capitals{0x0460, 0x0480, 2, 1},
    Capitals{0x048A, 0x04BE, 2, 1},  Capitals{0x04C0, 0x04C0, 1, 15}, Capitals{0x04C1, 0x04CD, 2, 1},
    Capitals{0x04D0, 0x052E, 2, 1},  Capitals{0x0531, 0x0556, 1, 48}, Capitals{0x1E00, 0x1E94, 2, 1},
    Capitals{0x1EA0, 0x1EFE, 2, 1},  Capitals{0xFF21, 0xFF3A, 1, 32},
};

std::uint32_t small(std::uint32_t c) {
    if (c == 0x0178) return 0x00FF;   // y with a diaeresis: the one whose small letter comes before
    const auto r = std::ranges::lower_bound(capitals, c, {}, &Capitals::last);
    const bool capital = r != capitals.end() && c >= r->first && (c - r->first) % r->step == 0;
    return capital ? c + r->offset : c;
}

bool continues(char c) { return (static_cast<unsigned char>(c) & 0xC0) == 0x80; }
char continuation(std::uint32_t bits) { return static_cast<char>(0x80 | (bits & 0x3F)); }

// Folds the letter at s[i] in place when it has two or three bytes; how many bytes were read.
std::size_t fold_at(std::string& s, std::size_t i) {
    const auto lead = static_cast<unsigned char>(s[i]);
    if ((lead & 0xE0) == 0xC0 && i + 1 < s.size() && continues(s[i + 1])) {
        const auto c = small((lead & 0x1Fu) << 6 | (static_cast<unsigned char>(s[i + 1]) & 0x3Fu));
        s[i] = static_cast<char>(0xC0 | c >> 6);
        s[i + 1] = continuation(c);
        return 2;
    }
    if ((lead & 0xF0) == 0xE0 && i + 2 < s.size() && continues(s[i + 1]) && continues(s[i + 2])) {
        const auto c = small((lead & 0x0Fu) << 12 | (static_cast<unsigned char>(s[i + 1]) & 0x3Fu) << 6 |
                             (static_cast<unsigned char>(s[i + 2]) & 0x3Fu));
        s[i] = static_cast<char>(0xE0 | c >> 12);
        s[i + 1] = continuation(c >> 6);
        s[i + 2] = continuation(c);
        return 3;
    }
    return 1;
}
} // namespace

bool has_non_ascii(std::string_view text) {
    return std::ranges::any_of(text, [](char c) { return (c & 0x80) != 0; });
}

std::string fold_case_beyond_ascii(std::string_view text) {
    std::string out(text);
    if (has_non_ascii(text))
        for (std::size_t i = 0; i < out.size();) i += fold_at(out, i);
    return out;
}

std::string fold_case(std::string_view text) {
    auto out = fold_case_beyond_ascii(text);
    for (auto& c : out)   // by hand: std::tolower goes through the locale
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
    return out;
}

} // namespace prism::core
