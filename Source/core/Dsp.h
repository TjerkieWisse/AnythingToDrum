#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

// Small offline signal helpers shared by the analysis and the drum maker.
namespace atd::dsp
{
constexpr double pi = 3.14159265358979323846;

inline float toDb (double gain) { return (float) (20.0 * std::log10 (std::max (gain, 1.0e-9))); }
inline float toGain (double db) { return (float) std::pow (10.0, db / 20.0); }

// Repeatable random numbers: the same sound and settings always make exactly the same drum.
struct Random
{
    explicit Random (uint64_t seed) : state (seed * 0x9E3779B97F4A7C15ull + 0x1234567ull) { next(); next(); }
    uint64_t next()
    {
        state ^= state << 13; state ^= state >> 7; state ^= state << 17;
        return state;
    }
    double uniform() { return (double) (next() >> 11) / 9007199254740992.0; } // [0, 1)
    double bipolar() { return uniform() * 2.0 - 1.0; }
    uint64_t state;
};

// Reads `count` samples from `in`, starting at `start` and moving `ratio` samples per output sample
// (2 = an octave up). Windowed sinc, with the cutoff lowered when speeding up so nothing aliases.
inline std::vector<float> readResampled (const std::vector<float>& in, double start, double ratio, int count)
{
    std::vector<float> out ((size_t) std::max (0, count), 0.0f);
    const int n = (int) in.size();
    if (std::abs (ratio - 1.0) < 1.0e-9 && start - std::floor (start) < 1.0e-9)
    {
        for (int i = 0; i < count; ++i)
            if (const int p = (int) start + i; p >= 0 && p < n)
                out[(size_t) i] = in[(size_t) p];
        return out;
    }
    // The filter, worked out once for 256 positions between two samples.
    constexpr int phases = 256;
    const double cutoff = std::min (1.0, 1.0 / ratio) * 0.95;
    const int half = (int) std::ceil (14.0 / cutoff), taps = 2 * half;
    std::vector<float> table ((size_t) ((phases + 1) * taps));
    for (int p = 0; p <= phases; ++p)
        for (int k = 0; k < taps; ++k)
        {
            const double x = (k - half + 1) - (double) p / phases, a = pi * x * cutoff;
            const double window = std::abs (x) > half ? 0.0 : 0.5 + 0.5 * std::cos (pi * x / half);
            table[(size_t) (p * taps + k)] = (float) (window * cutoff * (std::abs (a) < 1.0e-9 ? 1.0 : std::sin (a) / a));
        }
    for (int i = 0; i < count; ++i)
    {
        const double pos = start + i * ratio;
        const int whole = (int) std::floor (pos), first = whole - half + 1;
        if (first >= n)
            break;
        const double between = (pos - whole) * phases;
        const int p = (int) between;
        const float mix = (float) (between - p);
        const float *a = table.data() + p * taps, *b = a + taps;
        float sum = 0.0f;
        for (int k = std::max (0, -first), end = std::min (taps, n - first); k < end; ++k)
            sum += in[(size_t) (first + k)] * (a[k] + mix * (b[k] - a[k]));
        out[(size_t) i] = sum;
    }
    return out;
}

inline float peak (const std::vector<float>& x)
{
    float p = 0.0f;
    for (float v : x) p = std::max (p, std::abs (v));
    return p;
}

inline double rms (const float* x, int n)
{
    double s = 0.0;
    for (int i = 0; i < n; ++i) s += (double) x[i] * x[i];
    return n > 0 ? std::sqrt (s / n) : 0.0;
}

// Second-order high-pass, in place.
inline void highPass (std::vector<float>& x, double freq, double rate)
{
    const double w = 2.0 * pi * freq / rate, c = std::cos (w), a = std::sin (w) / (2.0 * 0.7071);
    const double b0 = (1.0 + c) / 2.0 / (1.0 + a), b1 = -2.0 * b0, a1 = -2.0 * c / (1.0 + a), a2 = (1.0 - a) / (1.0 + a);
    double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    for (auto& v : x)
    {
        const double y = b0 * v + b1 * x1 + b0 * x2 - a1 * y1 - a2 * y2;
        x2 = x1; x1 = v; y2 = y1; y1 = y;
        v = (float) y;
    }
}
} // namespace atd::dsp
