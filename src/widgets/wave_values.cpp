#include <prism/widgets/wave_values.hpp>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <limits>

namespace prism::plot {

namespace {

// Decimal costs the square of the width, for each value drawn, and the width is whatever a file says.
constexpr std::size_t kWidestDecimal = 256;

WaveRadix radix_for(std::size_t width, WaveRadix radix)
{
    const bool decimal = radix == WaveRadix::Decimal || radix == WaveRadix::Signed;
    return decimal && width > kWidestDecimal ? WaveRadix::Hex : radix;
}

bool all_known(std::string_view bits) { return bits.find_first_not_of("01") == std::string_view::npos; }

std::string extended(std::string_view bits, std::size_t width)
{
    if (bits.size() >= width) return std::string{bits.substr(bits.size() - width)};
    const char left = !bits.empty() && bits.front() != '1' ? bits.front() : '0';
    return std::string(width - bits.size(), left) + std::string{bits};
}

unsigned number_of(std::string_view known)
{
    unsigned n = 0;
    for (const char bit : known) n = n * 2 + (bit == '1');
    return n;
}

char digit_of(std::string_view bits)
{
    if (all_known(bits)) return "0123456789ABCDEF"[number_of(bits)];
    return std::ranges::all_of(bits, [&](char c) { return c == bits.front(); }) ? bits.front() : 'x';
}

std::string in_digits(std::string_view bits, std::size_t bits_a_digit)
{
    // The highest digit has fewer bits when the width is no multiple.
    std::string out;
    std::size_t taken = (bits.size() - 1) % bits_a_digit + 1;
    for (std::size_t at = 0; at < bits.size(); at += taken, taken = at ? bits_a_digit : taken) out += digit_of(bits.substr(at, taken));
    return out;
}

// Long division would do as well: buses are as wide as the design makes them, so no integer type holds them all.
std::string in_decimal(std::string_view known)
{
    std::string digits{'0'};   // the lowest first
    for (const char bit : known) {
        int carry = bit == '1';
        for (char& d : digits) {
            const int twice = (d - '0') * 2 + carry;
            d = static_cast<char>('0' + twice % 10);
            carry = twice / 10;
        }
        if (carry) digits += '1';
    }
    std::ranges::reverse(digits);
    return digits;
}

std::string without_sign(std::string_view negative)
{
    std::string out{negative};
    std::size_t i = out.size();
    while (i > 0 && out[i - 1] == '0') --i;
    for (std::size_t k = 0; k + 1 < i; ++k) out[k] = out[k] == '1' ? '0' : '1';
    return out;
}

std::string in_letters(std::string_view bits)
{
    std::string out;
    std::size_t taken = (bits.size() - 1) % 8 + 1;
    for (std::size_t at = 0; at < bits.size(); at += taken, taken = at ? 8 : taken) {
        const std::string_view letter = bits.substr(at, taken);
        const unsigned code = all_known(letter) ? number_of(letter) : 0u;
        if (code == 0 && out.empty() && all_known(letter)) continue;   // a text shorter than its bus
        out += code >= 0x20 && code < 0x7f ? static_cast<char>(code) : '.';
    }
    return out;
}

double number_written(std::string_view text)
{
    double value = 0.0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc{} && end == text.data() + text.size() ? value : std::numeric_limits<double>::quiet_NaN();
}

}   // namespace

std::string wave_value_text(std::string_view bits, std::size_t width, WaveRadix radix)
{
    if (radix == WaveRadix::Text || bits.empty()) return std::string{bits};
    const std::string all = extended(bits, std::max<std::size_t>(width, 1));
    switch (radix_for(width, radix)) {
    case WaveRadix::Binary: return all;
    case WaveRadix::Octal: return in_digits(all, 3);
    case WaveRadix::Ascii: return in_letters(all);
    case WaveRadix::Decimal: return all_known(all) ? in_decimal(all) : in_digits(all, 4);
    case WaveRadix::Signed:
        if (!all_known(all)) return in_digits(all, 4);
        return all.front() == '1' ? "-" + in_decimal(without_sign(all)) : in_decimal(all);
    default: return in_digits(all, 4);
    }
}

double wave_value_number(std::string_view bits, std::size_t width, WaveRadix radix)
{
    if (radix == WaveRadix::Text) return number_written(bits);
    const std::size_t wide = std::max<std::size_t>(width, 1);
    if (bits.empty() || !all_known(bits)) return std::numeric_limits<double>::quiet_NaN();
    if (bits.size() > wide) bits.remove_prefix(bits.size() - wide);
    double value = 0.0;
    for (const char bit : bits) value = value * 2.0 + (bit == '1');
    const bool negative = radix == WaveRadix::Signed && bits.size() == wide && bits.front() == '1';
    return negative ? value - std::ldexp(1.0, static_cast<int>(std::min<std::size_t>(wide, 1023))) : value;
}

std::size_t wave_value_length(std::size_t width, WaveRadix radix)
{
    width = std::max<std::size_t>(width, 1);
    switch (radix_for(width, radix)) {
    case WaveRadix::Text: return 0;
    case WaveRadix::Binary: return width;
    case WaveRadix::Octal: return (width + 2) / 3;
    case WaveRadix::Ascii: return (width + 7) / 8;
    case WaveRadix::Decimal: return static_cast<std::size_t>(static_cast<double>(width) * 0.30103) + 1;
    case WaveRadix::Signed: return static_cast<std::size_t>(static_cast<double>(width) * 0.30103) + 2;
    default: return (width + 3) / 4;
    }
}

}   // namespace prism::plot
