#include <prism/widgets/plot_dates.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>

namespace prism::plot {
namespace {

using std::chrono::days;
using std::chrono::floor;
using std::chrono::sys_days;
using std::chrono::year_month_day;

constexpr double second = 1.0, minute = 60.0, hour = 3600.0, day = 86400.0;
constexpr double earliest = -62135596800.0, latest = 253402300800.0;   // the years 1 to 9999
constexpr std::array day_parts{1 * second, 2 * second,  5 * second, 10 * second, 15 * second, 30 * second,
                               1 * minute, 2 * minute,  5 * minute, 10 * minute, 15 * minute, 30 * minute,
                               1 * hour,   2 * hour,    3 * hour,   6 * hour,    12 * hour};
constexpr std::array day_steps{1, 2, 7, 14};
constexpr std::array month_steps{1, 2, 3, 6};
constexpr std::array names{"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

struct Moment {
    int year;
    unsigned month, day;
    double seconds;   // of the day
};

Moment moment(double time) {
    const double whole = std::floor(time / day);
    const year_month_day date{sys_days{days{static_cast<std::int64_t>(whole)}}};
    return {static_cast<int>(date.year()), static_cast<unsigned>(date.month()), static_cast<unsigned>(date.day()), time - whole * day};
}

double seconds_of(int year, unsigned month) {
    const sys_days date{std::chrono::year{year} / std::chrono::month{month} / 1};
    return static_cast<double>(date.time_since_epoch().count()) * day;
}

template <class... Args>
std::string text(const char* format, Args... args) {
    std::array<char, 48> out{};
    std::snprintf(out.data(), out.size(), format, args...);
    return out.data();
}

std::string iso_day(const Moment& m) { return text("%04d-%02u-%02u", m.year, m.month, m.day); }

int decimals_of(double step) {
    return step >= 1.0 ? 0 : std::clamp(static_cast<int>(std::ceil(-std::log10(step) - 1e-9)), 1, 6);
}

std::string clock(double seconds, bool with_seconds, int decimals) {
    const auto whole = static_cast<int>(seconds);
    if (!with_seconds) return text("%02d:%02d", whole / 3600, whole / 60 % 60);
    if (decimals == 0) return text("%02d:%02d:%02d", whole / 3600, whole / 60 % 60, whole % 60);
    return text("%02d:%02d:%0*.*f", whole / 3600, whole / 60 % 60, decimals + 3, decimals, seconds - whole / 60 * 60);
}

void add_even(DateTicks& out, double min, double max, double step, double origin) {
    const double first = std::ceil((min - origin) / step);
    for (double n = first; origin + n * step <= max; ++n) out.at.push_back(origin + n * step);
}

void add_months(DateTicks& out, double min, double max, int step) {
    const Moment start = moment(min);
    int month = (start.year * 12 + static_cast<int>(start.month) - 1) / step * step;
    for (;; month += step) {
        if (month < 12) continue;   // before the year 1
        const double at = month / 12 > 9999 ? latest : seconds_of(month / 12, static_cast<unsigned>(month % 12) + 1);
        if (at > max || at >= latest) return;
        if (at >= min) out.at.push_back(at);
    }
}

int year_step(double years) {
    int step = 1;
    for (const int factor : {2, 5, 10, 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000}) {
        if (step >= years) break;
        step = factor;
    }
    return step;
}

enum class Kind { part, day, month, year };

// The label where nothing larger starts, and one that names the day, month or year that does.
std::string label(double time, Kind kind, double step) {
    const Moment m = moment(time);
    if (kind == Kind::part && m.seconds > 0.0) return clock(m.seconds, step < minute, decimals_of(step));
    if (kind == Kind::year || (m.month == 1 && m.day == 1)) return text("%d", m.year);
    if (kind == Kind::month) return names[m.month - 1];
    return text("%s %u", names[m.month - 1], m.day);
}

// Sub-second steps: 1, 2 or 5 of a power of ten.
double fine_step(double wanted) {
    const double magnitude = std::pow(10.0, std::floor(std::log10(wanted)));
    for (const double factor : {1.0, 2.0, 5.0})
        if (factor * magnitude >= wanted * (1.0 - 1e-9)) return factor * magnitude;
    return 10.0 * magnitude;
}

std::string shared(const DateTicks& ticks, Kind kind, double min, double max) {
    const Moment a = moment(min), b = moment(max);
    if (kind == Kind::year || a.year != b.year) return {};
    if (kind == Kind::part && a.month == b.month && a.day == b.day) return iso_day(a);
    const auto names_the_year = std::ranges::any_of(ticks.at, [](double at) {
        const Moment m = moment(at);
        return m.month == 1 && m.day == 1 && m.seconds == 0.0;
    });
    return names_the_year ? std::string{} : text("%d", a.year);
}

} // namespace

DateTicks date_ticks(double min, double max, int most) {
    DateTicks out;
    if (!(min < max) || !(min >= earliest) || !(max < latest) || most < 1) return out;
    const double wanted = (max - min) / most;
    Kind kind = Kind::part;
    double step = 0.0;
    if (wanted <= 0.5) {
        step = fine_step(std::max(wanted, 1e-6));
        // From the whole second before: a step counted from 1970 loses its last digits.
        add_even(out, min, max, step, std::floor(min));
    } else if (const auto* part = std::ranges::find_if(day_parts, [&](double p) { return p >= wanted; }); part != day_parts.end()) {
        step = *part;
        add_even(out, min, max, step, 0.0);
    } else if (const auto* some = std::ranges::find_if(day_steps, [&](int n) { return n * day >= wanted; }); some != day_steps.end()) {
        kind = Kind::day;
        step = *some * day;
        add_even(out, min, max, step, *some >= 7 ? 4 * day : 0.0);   // weeks start on a Monday, as 1970-01-05 was
    } else if (const auto* month = std::ranges::find_if(month_steps, [&](int n) { return n * 30.4 * day >= wanted; }); month != month_steps.end()) {
        kind = Kind::month;
        add_months(out, min, max, *month);
    } else {
        kind = Kind::year;
        add_months(out, min, max, 12 * year_step(wanted / (365.25 * day)));
    }
    for (const double at : out.at) out.labels.push_back(label(at, kind, step));
    out.during = shared(out, kind, min, max);
    return out;
}

std::string date_text(double time, double step) {
    if (!(time >= earliest && time < latest)) return {};
    const int decimals = decimals_of(std::max(step, 1e-6));
    const double grain = std::pow(10.0, -decimals);
    const Moment m = moment(std::min(std::round(time / grain) * grain, latest - 1.0));
    if (step >= day) return iso_day(m);
    return iso_day(m) + " " + clock(m.seconds, step < minute, decimals);
}

std::string duration_text(double seconds, double step) {
    if (!std::isfinite(seconds)) return {};
    const std::string sign = seconds < 0.0 ? "-" : "";
    const double length = std::abs(seconds);
    if (length < minute) return sign + text("%.*f s", decimals_of(std::max(step, 1e-6)), length);
    struct Unit { double size; const char* name; };
    constexpr std::array units{Unit{day, "d"}, Unit{hour, "h"}, Unit{minute, "min"}, Unit{second, "s"}};
    const auto* large = std::ranges::find_if(units, [&](const Unit& u) { return length >= u.size; });
    const Unit& small = *std::next(large);
    const double whole = std::round(length / small.size) * small.size;
    const double count = std::floor(whole / large->size);
    const double rest = std::round((whole - count * large->size) / small.size);
    const std::string first = sign + text("%.0f %s", count, large->name);
    return rest > 0.0 ? first + text(" %.0f %s", rest, small.name) : first;
}

} // namespace prism::plot
