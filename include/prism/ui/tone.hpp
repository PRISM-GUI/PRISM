#pragma once

#include <cstdint>

namespace prism::ui {

// How a line of text is coloured by what it says (Qt's foreground role): a log row, a line note.
enum class Tone : uint8_t { normal, muted, error, warning, info };

}
