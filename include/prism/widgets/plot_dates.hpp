#pragma once
#include <string>
#include <vector>

// Dates on an axis whose values are seconds since 1970-01-01 00:00 UTC: where the marks go and what they say.
// All times are UTC.
namespace prism::plot {

struct DateTicks {
    std::vector<double> at;             // the round times between `min` and `max`: seconds to years apart
    std::vector<std::string> labels;    // "14:30", or the day, month or year where a new one starts
    std::string during;                 // what all of them share and no label says: "2025-01-03", "2025", or ""
};

// `most`: how many marks have room. None for an axis that is not finite, empty, or out of the years 1 to 9999.
[[nodiscard]] DateTicks date_ticks(double min, double max, int most);

// `time` in full, as precise as the distance between two pixels, `step`, asks: "2025-01-03 14:30:05.250".
[[nodiscard]] std::string date_text(double time, double step);

// The time between two dates: "0.25 s", "3 min 20 s", "2 h 5 min", "4 d 6 h".
[[nodiscard]] std::string duration_text(double seconds, double step);

} // namespace prism::plot
