#pragma once
#include <cstddef>
#include <string>
#include <string_view>

// How a bus's value is written, from the bits a simulator or a logic analyser gives ("0110", x and z among them).
namespace prism::plot {

// Text: as it is given. The others read it as bits, the highest first.
enum class WaveRadix { Text, Hex, Decimal, Signed, Binary, Octal, Ascii };

// `bits` in `radix`, for a bus `width` bits wide. Fewer bits than that are extended on the left as simulators do: by x or z
// when they begin with it, else by 0. A decimal with an unknown bit is written in hexadecimal; a letter that cannot be
// written is a dot. Above 256 bits a decimal is written in hexadecimal too: it would cost the square of the width.
std::string wave_value_text(std::string_view bits, std::size_t width, WaveRadix radix);

// Its height on a curve: a number, two's complement with Signed; with Text the number written. NaN when it is not known.
double wave_value_number(std::string_view bits, std::size_t width, WaveRadix radix);

// The most letters a bus that wide needs.
std::size_t wave_value_length(std::size_t width, WaveRadix radix);

}   // namespace prism::plot
