#pragma once
// Terminal output as text and spans: SGR colours and looks, OSC 8 links. Everything else is dropped.
#include <prism/text/document.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace prism::text {

// One per stream: the SGR state carries from line to line.
class AnsiDecoder {
public:
    AnsiLine line(std::string_view raw);

    struct Look {
        std::optional<int> colour{}, background{};   // SGR numbers, 0-15
        bool bold = false, dim = false, italic = false, underline = false, inverse = false;
        std::string link;
        bool operator==(const Look&) const = default;
    };

private:
    Look look_;
};

}
