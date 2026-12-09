#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include "../examples/sdr_waterfall/radio_source.hpp"
#include "../examples/sdr_waterfall/sdr_app.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <complex>
#include <numbers>
#include <random>
#include <span>
#include <thread>
#include <vector>

#if defined(__unix__) || defined(__APPLE__)
#include <pthread.h>
#endif

using prism_examples::sdr::RadioConfig;
using prism_examples::sdr::RadioSource;
using prism_examples::sdr::SdrApp;
using prism_examples::sdr::Source;
using prism_examples::sdr::bin_frequency;
using prism_examples::sdr::kMicSamples;
using prism_examples::sdr::kRadioBins;
using prism_examples::sdr::mic_spectrum_row;
using prism_examples::sdr::spectrum_row;
using prism_examples::sdr::supported_size;

namespace {

// 1.6 MHz is the rate at which 200 kHz falls exactly on a bin centre (bin 2560) of a 4096-point
// row, which the 0 dB normalisation checks need.
constexpr double kToneRate = 1.6e6;

std::vector<std::complex<float>> complex_tone(double hz, double rate, std::size_t n) {
    std::vector<std::complex<float>> out(n);
    for (std::size_t i = 0; i < n; ++i) {
        const double phase = 2.0 * std::numbers::pi * hz * static_cast<double>(i) / rate;
        out[i] = std::complex<float>(std::cos(phase), std::sin(phase));
    }
    return out;
}

float median(std::span<const float> values) {
    std::vector<float> v(values.begin(), values.end());
    std::sort(v.begin(), v.end());
    return v[v.size() / 2];
}

std::size_t loudest(std::span<const float> row) {
    return static_cast<std::size_t>(std::max_element(row.begin(), row.end()) - row.begin());
}

} // namespace

TEST_CASE("a full-scale tone at a bin centre reads 0 dB in its bin") {
    constexpr std::size_t n = 4096;
    const auto iq = complex_tone(200e3, kToneRate, n);
    std::vector<float> row(n);
    spectrum_row(iq, row);

    CHECK(bin_frequency(n / 2 + 512, n, kToneRate) == doctest::Approx(200e3));
    CHECK(loudest(row) == n / 2 + 512);
    CHECK(std::abs(row[n / 2 + 512]) <= 0.5);
}

TEST_CASE("DC lands in the middle bin") {
    constexpr std::size_t n = 1024;
    const auto iq = complex_tone(0.0, 1.0, n);
    std::vector<float> row(n);
    spectrum_row(iq, row);

    CHECK(loudest(row) == n / 2);
    CHECK(std::abs(row[n / 2]) <= 0.5);
}

TEST_CASE("bin frequency runs from -sr/2 up through DC") {
    CHECK(bin_frequency(0, 1024, 2.4e6) == doctest::Approx(-1.2e6));
    CHECK(bin_frequency(512, 1024, 2.4e6) == doctest::Approx(0.0));
    CHECK(bin_frequency(1024, 1024, 2.4e6) == doctest::Approx(1.2e6));
}

TEST_CASE("the noise floor of a default-config source matches the theory") {
    constexpr std::size_t n = 4096;
    RadioSource source;
    CHECK(source.sample_rate() == 2.4e6);
    std::vector<std::complex<float>> iq(n);
    source.next_block(iq);
    std::vector<float> row(n);
    spectrum_row(iq, row);

    // A bin's |X|² for white noise is exponential with mean P·Σw²: P is the power per sample
    // (10^(noise_db/10)) and the Hann window sums to 3n/8 in squares; the median of that
    // exponential is the mean times ln 2. Normalised by (n/2)² (a full-scale complex tone's
    // |X|) the floor is noise_db + 10·log10(3·ln 2/(2n)) ≈ -115.96 dB for the defaults.
    const double expected = -80.0 + 10.0 * std::log10(3.0 * std::log(2.0) / (2.0 * static_cast<double>(n)));
    CHECK(std::abs(median(row) - expected) <= 3.0);
}

TEST_CASE("the +200 kHz carrier stands well above the noise floor") {
    constexpr std::size_t n = 4096;
    RadioSource source;
    std::vector<std::complex<float>> iq(n);
    source.next_block(iq);
    std::vector<float> row(n);
    spectrum_row(iq, row);

    const double bin_hz = source.sample_rate() / static_cast<double>(n);
    const std::size_t centre = static_cast<std::size_t>(
        std::round((200e3 + source.sample_rate() / 2.0) / bin_hz));
    const float peak = std::max({row[centre - 1], row[centre], row[centre + 1]});
    CHECK(peak - median(row) >= 40.0);
}

TEST_CASE("the same seed gives identical samples, a different seed does not") {
    RadioSource a, b;
    std::vector<std::complex<float>> x(1024), y(1024);
    a.next_block(x);
    b.next_block(y);
    CHECK(x == y);

    RadioSource other{RadioConfig{2.4e6, 7, -80.f}};
    other.next_block(y);
    CHECK(x != y);
}

TEST_CASE("consecutive blocks are one continuous signal") {
    RadioSource stepped;
    std::vector<std::complex<float>> first(1024), second(1024);
    stepped.next_block(first);
    stepped.next_block(second);

    RadioSource whole;
    std::vector<std::complex<float>> once(2048);
    whole.next_block(once);

    CHECK(std::equal(first.begin(), first.end(), once.begin()));
    CHECK(std::equal(second.begin(), second.end(), once.begin() + 1024));
}

TEST_CASE("skip_to a burst-ON time shows +350 kHz strong; a burst-OFF time does not") {
    constexpr std::size_t n = 1024;
    const double rate = 2.4e6;
    const RadioConfig quiet{rate, 1, -120.f};   // very low noise floor
    const double bin_hz = rate / double(n);
    const std::size_t centre = std::size_t(std::round((350e3 + rate / 2.0) / bin_hz));

    RadioSource on{quiet};
    on.skip_to(0.81);   // fmod(0.81, 0.4) = 0.01 < 0.05: burst ON
    std::vector<std::complex<float>> iq(n);
    on.next_block(iq);
    std::vector<float> row(n);
    spectrum_row(iq, row);
    const float on_peak = std::max({row[centre - 1], row[centre], row[centre + 1]});
    CHECK(on_peak - median(row) >= 40.0);

    RadioSource off{quiet};
    off.skip_to(0.9);   // fmod(0.9, 0.4) = 0.1 > 0.05: burst OFF
    off.next_block(iq);
    spectrum_row(iq, row);
    const float off_peak = std::max({row[centre - 1], row[centre], row[centre + 1]});
    CHECK(off_peak - median(row) < 10.0);
}

TEST_CASE("skip_to(5.0) puts the sweep at 0 Hz") {
    constexpr std::size_t n = 1024;
    const double rate = 2.4e6;
    RadioSource src{RadioConfig{rate, 1, -120.f}};
    src.skip_to(5.0);   // -900 kHz + 1.8e5 * 5 = 0 Hz
    std::vector<std::complex<float>> iq(n);
    src.next_block(iq);
    std::vector<float> row(n);
    spectrum_row(iq, row);
    // The sweep is the only tone at 0 Hz (bin n/2); the other carriers sit at fixed frequencies.
    const std::size_t dc = n / 2;
    float sweep = row[dc];
    for (std::ptrdiff_t d = -3; d <= 3; ++d) sweep = std::max(sweep, row[dc + d]);
    CHECK(sweep - median(row) >= 40.0);
}

TEST_CASE("skip_to an earlier time than the current one changes nothing") {
    const RadioConfig cfg{2.4e6, 1, -80.f};
    RadioSource a{cfg}, b{cfg};
    a.skip_to(2.0);
    a.skip_to(1.0);   // earlier than the current time: must be ignored
    b.skip_to(2.0);
    std::vector<std::complex<float>> x(1024), y(1024);
    a.next_block(x);
    b.next_block(y);
    CHECK(x == y);
}

TEST_CASE("spectrum rows stay finite and above the floor") {
    constexpr std::size_t n = 4096;
    RadioSource source;
    std::vector<std::complex<float>> iq(n);
    source.next_block(iq);
    std::vector<float> row(n);
    spectrum_row(iq, row);
    for (float value : row) {
        CHECK(std::isfinite(value));
        CHECK(value >= -200.0f);
    }

    // Silence floors at -200 dB, not -inf.
    std::vector<std::complex<float>> silence(256, std::complex<float>{});
    std::vector<float> quiet(256);
    spectrum_row(silence, quiet);
    for (float value : quiet) CHECK(value == -200.0f);
}

#if defined(__unix__) || defined(__APPLE__)
// A browser thread has a 64 KB stack (Emscripten's default). A 4096-point row once kept its
// buffers and FFT tables on the stack (about 100 KB once inlined), overflowed it and corrupted
// the heap. 32 KB here, so the test also holds under the -O0 frame layout.
void* spectrum_on_small_stack(void* out) {
    std::vector<std::complex<float>> iq(4096, std::complex<float>{1.0f, 0.0f});
    std::vector<float> row(4096);
    spectrum_row(iq, row);
    std::vector<float> mono(4096, 1.0f);
    std::vector<float> half(2048);
    mic_spectrum_row(mono, half);
    *static_cast<float*>(out) = row[2048] + half[0];
    return nullptr;
}

TEST_CASE("a 4096-point row fits a small thread stack") {
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 32 * 1024);
    float result = 0.0f;
    pthread_t thread;
    REQUIRE(pthread_create(&thread, &attr, spectrum_on_small_stack, &result) == 0);
    pthread_join(thread, nullptr);
    pthread_attr_destroy(&attr);
    CHECK(std::isfinite(result));
}
#endif

std::vector<float> real_tone(double hz, double rate, std::size_t n) {
    std::vector<float> out(n);
    for (std::size_t i = 0; i < n; ++i) {
        const double phase = 2.0 * std::numbers::pi * hz * static_cast<double>(i) / rate;
        out[i] = static_cast<float>(std::sin(phase));
    }
    return out;
}

TEST_CASE("a full-scale real tone reads -6 dB at its bin centre (single-sided)") {
    constexpr std::size_t n = 4096;
    const double rate = 48000.0;
    // 5859.375 Hz is bin 500 exactly: 500 * 48000 / 4096.
    const auto mono = real_tone(5859.375, rate, n);
    std::vector<float> row(n / 2);
    mic_spectrum_row(mono, row);

    // A real tone's power splits between bins k and n-k; keeping only 0..n/2-1 leaves half,
    // i.e. -6 dB relative to the full-scale complex-tone reference.
    CHECK(loudest(row) == 500);
    CHECK(std::abs(row[500] - (-6.0206)) <= 0.5);
}

TEST_CASE("DC lands in the first mic bin and reads 0 dB full scale") {
    constexpr std::size_t n = 1024;
    std::vector<float> mono(n, 1.0f);
    std::vector<float> row(n / 2);
    mic_spectrum_row(mono, row);

    CHECK(loudest(row) == 0);
    CHECK(std::abs(row[0]) <= 0.5);
}

TEST_CASE("mic noise floor matches the theory") {
    constexpr std::size_t n = 4096;
    std::mt19937 rng(7);
    std::normal_distribution<float> gauss(0.0f, 1.0f);
    const float sigma = std::sqrt(std::pow(10.0, -80.0 / 10.0));
    std::vector<float> mono(n);
    for (float& sample : mono) sample = sigma * gauss(rng);
    std::vector<float> row(n / 2);
    mic_spectrum_row(mono, row);

    // Same theory as the IQ row: the single-sided bins 1..n/2-1 carry the same per-bin power.
    const double expected = -80.0 + 10.0 * std::log10(3.0 * std::log(2.0) / (2.0 * static_cast<double>(n)));
    CHECK(std::abs(median(row) - expected) <= 3.0);
}

TEST_CASE("mic rows stay finite and above the floor") {
    constexpr std::size_t n = 256;
    std::vector<float> silence(n, 0.0f);
    std::vector<float> row(n / 2);
    mic_spectrum_row(silence, row);
    for (float value : row) {
        CHECK(std::isfinite(value));
        CHECK(value == -200.0f);
    }
}

TEST_CASE("checking pause sets the pause flag the producer reads") {
    SdrApp app;
    CHECK(!app.paused.load());
    app.pause.update([](auto& box) { box.checked = true; });
    CHECK(app.paused.load());
}

TEST_CASE("changing the colormap repaints the waterfall panel") {
    SdrApp app;
    const auto before = app.waterfall_panel->revision.get();
    app.cmap.update([](auto& d) { d.value = prism::plot::ColorMap::Magma; });
    CHECK(app.waterfall_panel->revision.get() > before);
}

TEST_CASE("unsupported sizes are rejected and floor the row") {
    CHECK(supported_size(2));
    CHECK(supported_size(1024));
    CHECK(supported_size(4096));
    CHECK(!supported_size(1));
    CHECK(!supported_size(3));
    CHECK(!supported_size(3000));
    CHECK(!supported_size(8192));

    // In a debug build the assert in spectrum_row aborts before the fill runs, so the release
    // fill is only exercised when asserts are compiled out.
#ifdef NDEBUG
    std::vector<std::complex<float>> iq(3000);
    std::vector<float> row(3000);
    spectrum_row(iq, row);
    for (float v : row) CHECK(v == -200.0f);
#endif
}

// Kept last: on a build where the switch hangs or corrupts the grid, this case kills the
// whole binary and the cases after it would not run.
TEST_CASE("switching source swaps the grid size and returns") {
    SdrApp app;
    app.start_producer();
    CHECK(app.grid->bins() == kRadioBins);

    // The switch must return: run it on a thread and let a watchdog abort the run if it does
    // not finish within 2 s, so a stuck join cannot hang the whole suite.
    std::atomic<bool> done{false};
    std::atomic<bool> ok{true};
    std::thread worker([&] {
        app.source.update([](auto& d) { d.value = Source::Microphone; });
        if (app.grid->bins() != kMicSamples / 2) ok = false;
        app.source.update([](auto& d) { d.value = Source::Radio; });
        if (app.grid->bins() != kRadioBins) ok = false;
        done = true;
    });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (!done.load()) {
        if (std::chrono::steady_clock::now() >= deadline) {
            DOCTEST_FAIL("source switch did not return within 2 s");
            std::quick_exit(1);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    worker.join();
    CHECK(ok.load());
}
