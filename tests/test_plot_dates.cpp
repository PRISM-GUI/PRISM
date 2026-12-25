#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/widgets/plot_dates.hpp>

#include <cmath>
#include <limits>

using prism::plot::date_text;
using prism::plot::date_ticks;
using Labels = std::vector<std::string>;

namespace {
constexpr double jan_3 = 1735862400.0;   // 2025-01-03 00:00 UTC
constexpr double hour = 3600.0, day = 86400.0;
}

TEST_CASE("within a day: round hours and minutes, and the day they share") {
    const auto ticks = date_ticks(jan_3 + 9.2 * hour, jan_3 + 15.1 * hour, 6);
    CHECK(ticks.labels == Labels{"10:00", "11:00", "12:00", "13:00", "14:00", "15:00"});
    CHECK(ticks.at.front() == jan_3 + 10 * hour);
    CHECK(ticks.during == "2025-01-03");
    CHECK(date_ticks(jan_3 + 60, jan_3 + 160, 5).labels == Labels{"00:01:00", "00:01:30", "00:02:00", "00:02:30"});
}

TEST_CASE("the mark where a day, a month or a year starts names it") {
    CHECK(date_ticks(jan_3 - 13 * hour, jan_3 + 13 * hour, 5).labels == Labels{"12:00", "18:00", "Jan 3", "06:00", "12:00"});
    CHECK(date_ticks(jan_3 - 4 * day, jan_3 + day, 6).labels == Labels{"Dec 30", "Dec 31", "2025", "Jan 2", "Jan 3", "Jan 4"});
    const auto months = date_ticks(jan_3 - 70 * day, jan_3 + 100 * day, 6);
    CHECK(months.labels == Labels{"Nov", "Dec", "2025", "Feb", "Mar", "Apr"});
    CHECK(months.during == "");
    CHECK(date_ticks(jan_3, jan_3 + 100 * day, 6).during == "2025");
}

TEST_CASE("weeks start on a Monday, years step evenly") {
    const auto weeks = date_ticks(jan_3, jan_3 + 40 * day, 6);
    CHECK(weeks.labels.front() == "Jan 6");   // a Monday
    CHECK(date_ticks(jan_3 - 30 * 365.25 * day, jan_3, 4).labels == Labels{"2000", "2010", "2020"});
    CHECK(date_ticks(-60e9, 200e9, 6).labels.size() <= 7);
}

TEST_CASE("less than a second between two marks") {
    const auto ticks = date_ticks(jan_3 + 0.05, jan_3 + 0.95, 4);
    CHECK(ticks.labels == Labels{"00:00:00.5"});
    CHECK(date_ticks(jan_3 + 1.0, jan_3 + 1.01, 5).labels.at(1) == "00:00:01.002");
}

TEST_CASE("no more marks than have room, whatever the width") {
    for (double width = 1e-3; width < 2e11; width *= 1.7)
        for (const int most : {1, 3, 8}) {
            const auto ticks = date_ticks(jan_3, jan_3 + width, most);
            CHECK(ticks.at.size() <= static_cast<std::size_t>(most) + 1);
            CHECK(ticks.at.size() == ticks.labels.size());
            for (const double at : ticks.at) CHECK((at >= jan_3 && at <= jan_3 + width));
        }
}

TEST_CASE("before 1970, and what is no date") {
    CHECK(date_ticks(-day, day, 4).labels == Labels{"Dec 31", "12:00", "1970", "12:00", "Jan 2"});
    constexpr double inf = std::numeric_limits<double>::infinity();
    CHECK(date_ticks(1.0, 1.0, 4).at.empty());
    CHECK(date_ticks(-inf, inf, 4).at.empty());
    CHECK(date_ticks(std::nan(""), 1.0, 4).at.empty());
    CHECK(date_ticks(0.0, 1e13, 4).at.empty());
    CHECK(date_text(1e13, 1.0) == "");
}

TEST_CASE("the time between two dates") {
    CHECK(prism::plot::duration_text(0.25, 0.01) == "0.25 s");
    CHECK(prism::plot::duration_text(200.0, 1.0) == "3 min 20 s");
    CHECK(prism::plot::duration_text(2 * hour + 300.0, 1.0) == "2 h 5 min");
    CHECK(prism::plot::duration_text(4 * day + 6 * hour, 1.0) == "4 d 6 h");
    CHECK(prism::plot::duration_text(-120.0, 1.0) == "-2 min");
    CHECK(prism::plot::duration_text(std::nan(""), 1.0) == "");
}

TEST_CASE("a time in full, as precise as the pixels are apart") {
    const double at = jan_3 + 14 * hour + 30 * 60 + 5.25;
    CHECK(date_text(at, 0.001) == "2025-01-03 14:30:05.250");
    CHECK(date_text(at, 1.0) == "2025-01-03 14:30:05");
    CHECK(date_text(at, 60.0) == "2025-01-03 14:30");
    CHECK(date_text(at, day) == "2025-01-03");
    CHECK(date_text(jan_3 + 59.9999, 0.01) == "2025-01-03 00:01:00.00");   // never :60
    CHECK(date_text(-0.5, 0.1) == "1969-12-31 23:59:59.5");
}
