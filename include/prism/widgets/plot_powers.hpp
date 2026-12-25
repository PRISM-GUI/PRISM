#pragma once
#include <prism/widgets/plot_render.hpp>

#include <string>
#include <vector>

// An axis of powers of ten: what is drawn are the logarithms (base 10) of the values, what is read are the values.
namespace prism::plot {

struct PowerTicks {
    TickList at;                       // logarithms, as the axis
    std::vector<std::string> labels;   // of each: "10⁴", or "20" where less than two powers are in sight
    TickList between;                  // the 2, 3 ... 9 of each power, without a label; none when there are many powers
};

// At most about `most` labelled ones between two logarithms.
PowerTicks power_ticks(double min, double max, int most);

// The value whose logarithm this is: "10⁴", "2.5×10⁴", "250" up to four digits.
std::string power_text(double logarithm);

} // namespace prism::plot
