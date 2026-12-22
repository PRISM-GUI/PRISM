#pragma once

#include <cstdint>

namespace prism::ui {

// How a line of text is coloured by what it says (Qt's foreground role): a log row, a line note, a tree
// row's icon. The last three are a version control's marks, in the colours of the gutter's bars.
enum class Tone : uint8_t { normal, muted, error, warning, info, added, modified, deleted };

}
