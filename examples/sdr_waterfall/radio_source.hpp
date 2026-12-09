#pragma once

#include <complex>
#include <cstddef>
#include <cstdint>
#include <random>
#include <span>

// The synthetic "radio" the waterfall demo listens to: deterministic IQ samples (white noise
// plus steady carriers, a 10 s sweep and a burst) and the Hann-windowed spectrum rows the
// waterfall draws. Pure: no threads, no IO.
namespace prism_examples::sdr {

struct RadioConfig {
    double sample_rate = 2.4e6;
    std::uint32_t seed = 1;
    float noise_db = -80.f;   // noise power per sample, dB relative to full scale
};

// A sample stream whose time -- and every tone's phase -- continues across next_block calls.
class RadioSource {
public:
    explicit RadioSource(RadioConfig = {});
    void next_block(std::span<std::complex<float>> out);
    // Advance the source's time to `seconds` without producing samples (a no-op if `seconds` is
    // not ahead of the current time): every tone's phase moves by its frequency times the skipped
    // time, and the sample count that the AM, sweep and burst read their time from jumps to match.
    void skip_to(double seconds);
    double sample_rate() const;

private:
    std::complex<double> next_sample();
    double next_gaussian();

    RadioConfig config_{};
    std::mt19937 rng_{};
    double spare_ = 0.0;
    bool have_spare_ = false;
    double sigma_ = 0.0;
    std::size_t count_ = 0;
    double phase_a_ = 0.0;
    double phase_b_ = 0.0;
    double phase_c_ = 0.0;
    double phase_sweep_ = 0.0;
    double phase_burst_ = 0.0;
};

// A sample count the spectrum rows support: a power of two from 2 to 4096.
bool supported_size(std::size_t n);

// Hann-windowed power spectrum of n = iq.size() complex samples (a power of two up to 4096):
// out_db[k] is the power in dB at -sr/2 + k·sr/n, so DC sits in bin n/2. 0 dB is a full-scale
// (amplitude 1) complex tone at a bin centre, and the floor is -200 dB. out_db.size() must
// equal iq.size(); with an unsupported size out_db is filled with the -200 dB floor instead.
void spectrum_row(std::span<const std::complex<float>> iq, std::span<float> out_db);

// Single-sided spectrum of n = mono.size() real samples (a power of two up to 4096), the
// microphone case: out_db[k] is the power in dB at k·sr/n for k in 0..n/2-1, so the row runs
// from DC to just below sr/2. Same window, 0 dB normalisation and -200 dB floor as spectrum_row;
// a full-scale real tone at a bin centre reads -6 dB (its power splits between bins k and n-k,
// only the first kept). out_db.size() must be mono.size()/2; with an unsupported size out_db
// is filled with the -200 dB floor instead.
void mic_spectrum_row(std::span<const float> mono, std::span<float> out_db);

// Frequency of bin k of an n-point row sampled at sample_rate.
double bin_frequency(std::size_t bin, std::size_t n, double sample_rate);

} // namespace prism_examples::sdr
