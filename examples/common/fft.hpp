#pragma once

#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <numbers>

// DSP shared by the examples: the synth rack's analyzer and the SDR demo's spectrum rows both
// run this FFT.
namespace prism_examples {

// Iterative radix-2 FFT, twiddles precomputed once, in place on two float arrays.
template <std::size_t N>
class Fft {
    static_assert(std::has_single_bit(N), "N must be a power of two");

public:
    Fft() {
        for (std::size_t i = 0; i < N / 2; ++i) {
            const double angle = -2.0 * std::numbers::pi * static_cast<double>(i) / static_cast<double>(N);
            cos_[i] = static_cast<float>(std::cos(angle));
            sin_[i] = static_cast<float>(std::sin(angle));
        }
    }

    void forward(float* re, float* im) const noexcept {
        bit_reverse(re, im);
        for (std::size_t len = 2; len <= N; len <<= 1) {
            const std::size_t half = len >> 1;
            const std::size_t stride = N / len;
            for (std::size_t base = 0; base < N; base += len)
                for (std::size_t k = 0; k < half; ++k) {
                    const float wr = cos_[k * stride];
                    const float wi = sin_[k * stride];
                    const std::size_t a = base + k;
                    const std::size_t b = a + half;
                    const float tr = re[b] * wr - im[b] * wi;
                    const float ti = re[b] * wi + im[b] * wr;
                    re[b] = re[a] - tr;
                    im[b] = im[a] - ti;
                    re[a] += tr;
                    im[a] += ti;
                }
        }
    }

private:
    void bit_reverse(float* re, float* im) const noexcept {
        for (std::size_t i = 1, j = 0; i < N; ++i) {
            std::size_t bit = N >> 1;
            for (; (j & bit) != 0u; bit >>= 1) j ^= bit;
            j ^= bit;
            if (i < j) {
                std::swap(re[i], re[j]);
                std::swap(im[i], im[j]);
            }
        }
    }

    std::array<float, N / 2> cos_{};
    std::array<float, N / 2> sin_{};
};

} // namespace prism_examples
