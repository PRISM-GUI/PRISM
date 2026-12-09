#include "radio_source.hpp"

#include "../common/fft.hpp"

#include <algorithm>
#include <bit>
#include <cassert>
#include <cmath>
#include <memory>
#include <numbers>
#include <vector>

namespace prism_examples::sdr {

namespace {

double db_amp(double db) { return std::pow(10.0, db / 20.0); }

std::complex<double> unit(double phase) { return {std::cos(phase), std::sin(phase)}; }

void step_phase(double& phase, double delta) {
    phase = std::fmod(phase + delta, 2.0 * std::numbers::pi);
}

} // namespace

RadioSource::RadioSource(RadioConfig config)
    : config_(config), rng_(config.seed) {
    // The noise's power per sample is 10^(noise_db/10); each of the two components carries half.
    sigma_ = std::sqrt(std::pow(10.0, config_.noise_db / 10.0) / 2.0);
}

double RadioSource::sample_rate() const { return config_.sample_rate; }

double RadioSource::next_gaussian() {
    if (have_spare_) {
        const double value = spare_;
        have_spare_ = false;
        return value;
    }
    // std::normal_distribution is not required to be bit-reproducible across standard
    // libraries, so the noise is our own Box-Muller over the standardised mt19937.
    const double u1 = 1.0 - rng_() * (1.0 / 4294967295.0);   // (0, 1]
    const double u2 = rng_() * (1.0 / 4294967295.0);          // [0, 1)
    const double radius = std::sqrt(-2.0 * std::log(u1));
    const double angle = 2.0 * std::numbers::pi * u2;
    spare_ = radius * std::sin(angle);
    have_spare_ = true;
    return radius * std::cos(angle);
}

std::complex<double> RadioSource::next_sample() {
    const double sr = config_.sample_rate;
    const double t = static_cast<double>(count_++) / sr;
    const double w = 2.0 * std::numbers::pi;
    std::complex<double> s{sigma_ * next_gaussian(), sigma_ * next_gaussian()};

    step_phase(phase_a_, -w * 400e3 / sr);
    s += db_amp(-30.0) * unit(phase_a_);
    step_phase(phase_b_, w * 200e3 / sr);
    // AM at 1 kHz, depth 0.5.
    s += db_amp(-20.0) * (1.0 + 0.5 * std::cos(w * 1000.0 * t)) * unit(phase_b_);
    step_phase(phase_c_, w * 650e3 / sr);
    s += db_amp(-40.0) * unit(phase_c_);

    // A sweep from -900 kHz to +900 kHz over 10 s, wrapping: the frequency jumps at the wrap,
    // the phase (integrated per sample) does not.
    const double sweep_t = std::fmod(t, 10.0);
    step_phase(phase_sweep_, w * (-900e3 + 1.8e5 * sweep_t) / sr);
    s += db_amp(-30.0) * unit(phase_sweep_);

    // A burst at +350 kHz: 50 ms on every 400 ms.
    step_phase(phase_burst_, w * 350e3 / sr);
    if (std::fmod(t, 0.4) < 0.05) s += db_amp(-25.0) * unit(phase_burst_);
    return s;
}

void RadioSource::next_block(std::span<std::complex<float>> out) {
    for (std::complex<float>& sample : out) sample = static_cast<std::complex<float>>(next_sample());
}

void RadioSource::skip_to(double seconds) {
    const double sr = config_.sample_rate;
    const double now = static_cast<double>(count_) / sr;
    if (seconds <= now) return;   // never backwards
    const double dt = seconds - now;
    const double w = 2.0 * std::numbers::pi;
    // Each tone's phase moves by its frequency times the skipped time (the sweep by its
    // current frequency -- the spectrum reads power, so it never sees the phase). The AM,
    // sweep and burst read their time from count_, so jumping count_ makes them follow.
    step_phase(phase_a_, -w * 400e3 * dt);
    step_phase(phase_b_, w * 200e3 * dt);
    step_phase(phase_c_, w * 650e3 * dt);
    step_phase(phase_sweep_, w * (-900e3 + 1.8e5 * std::fmod(seconds, 10.0)) * dt);
    step_phase(phase_burst_, w * 350e3 * dt);
    count_ = static_cast<std::size_t>(std::llround(seconds * sr));
}

namespace sdr_detail {

// Fft is templated on its size, so runtime-sized rows dispatch down a power-of-two chain.
// shifted=true reads fftshifted bins (out_db.size() == N, bin k at -sr/2 + k·sr/n);
// shifted=false reads the first N/2 bins in place (out_db.size() == N/2, bin k at k·sr/n).
template <std::size_t N>
void row_impl(std::span<const std::complex<float>> iq, std::span<float> out_db, bool shifted) {
    if (iq.size() == N) {
        // On the heap: a browser thread's stack is 64 KB, and a 4096-point row's buffers and
        // FFT tables are about 48 KB per size, more once the size chain is inlined.
        std::vector<float> re(N), im(N);
        for (std::size_t i = 0; i < N; ++i) {
            const double phase = 2.0 * std::numbers::pi * static_cast<double>(i) / static_cast<double>(N);
            const float window = 0.5f - 0.5f * static_cast<float>(std::cos(phase));
            re[i] = iq[i].real() * window;
            im[i] = iq[i].imag() * window;
        }
        const auto fft = std::make_unique<prism_examples::Fft<N>>();
        fft->forward(re.data(), im.data());
        for (std::size_t k = 0; k < out_db.size(); ++k) {
            const std::size_t src = shifted ? (k + N / 2) % N : k;
            const double magnitude = std::hypot(re[src], im[src]);
            // A full-scale complex tone at a bin centre has |X| = n/2 (the Hann window sums to
            // n/2), so 20·log10(2|X|/n) reads 0 dB there; zero power floors at -200 dB.
            out_db[k] = std::max(-200.0f, static_cast<float>(20.0 * std::log10(2.0 * magnitude / static_cast<double>(N))));
        }
    } else if constexpr (N > 2) {
        row_impl<N / 2>(iq, out_db, shifted);
    }
}

} // namespace sdr_detail

bool supported_size(std::size_t n) {
    return n >= 2 && std::has_single_bit(n) && n <= 4096;
}

void spectrum_row(std::span<const std::complex<float>> iq, std::span<float> out_db) {
    assert(iq.size() == out_db.size() && supported_size(iq.size()));
    // With asserts compiled out an unsupported size would match no row_impl and leave out_db
    // untouched, so floor it instead.
    if (!supported_size(iq.size())) {
        std::fill(out_db.begin(), out_db.end(), -200.0f);
        return;
    }
    sdr_detail::row_impl<4096>(iq, out_db, true);
}

void mic_spectrum_row(std::span<const float> mono, std::span<float> out_db) {
    assert(mono.size() == 2 * out_db.size() && supported_size(mono.size()));
    if (!supported_size(mono.size())) {
        std::fill(out_db.begin(), out_db.end(), -200.0f);
        return;
    }
    // Pack the real samples as complex with zero imaginary part and take the single-sided bins.
    std::vector<std::complex<float>> iq(mono.size());
    for (std::size_t i = 0; i < mono.size(); ++i) iq[i] = {mono[i], 0.0f};
    sdr_detail::row_impl<4096>(iq, out_db, false);
}

double bin_frequency(std::size_t bin, std::size_t n, double sample_rate) {
    return -sample_rate / 2.0 + static_cast<double>(bin) * sample_rate / static_cast<double>(n);
}

} // namespace prism_examples::sdr
