#include "DrumMaker.h"

#include <juce_dsp/juce_dsp.h>

namespace atd
{
namespace
{
using Buffer = std::vector<float>;
int samples (double seconds) { return (int) std::lround (seconds * workRate); }

// 1 at t = 0, 60 dB down at t = t60.
double decay (double t, double t60) { return std::exp (-6.9078 * t / t60); }

double mix (double a, double b, double part) { return a + (b - a) * part; }

// 0 below `from`, 1 above `to`, smooth in between.
double ramp (double x, double from, double to)
{
    const double t = juce::jlimit (0.0, 1.0, (x - from) / (to - from));
    return t * t * (3.0 - 2.0 * t);
}

void addTo (Buffer& out, const Buffer& in, double gain)
{
    if (in.size() > out.size()) out.resize (in.size(), 0.0f);
    for (size_t i = 0; i < in.size(); ++i) out[i] += in[i] * (float) gain;
}

// Its loudest 5 ms at 1, so layers can be mixed by ear-sized numbers.
void normalise (Buffer& x)
{
    double top = 0.0;
    constexpr int block = 220;
    for (int s = 0; s + block <= (int) x.size(); s += block / 2) top = std::max (top, dsp::rms (x.data() + s, block));
    if (top > 1.0e-7)
        for (auto& v : x) v *= (float) (1.0 / top);
}

template <typename Envelope>
void shape (Buffer& x, Envelope&& envelope)
{
    for (size_t i = 0; i < x.size(); ++i) x[i] *= (float) envelope (i / workRate);
}

//==============================================================================
// The part of the sound a drum is made from.
struct Part
{
    Buffer x;            // it, with a little of what came before
    int start = 0;       // where it begins in `x`; it ends where `x` does
    Moment moment;
    int length() const { return (int) x.size() - start; }
};

// Only what belongs to this moment, so nothing made from it can reach the next hit.
Part cut (const Sound& sound, const Moment& m)
{
    Part p;
    const int size = (int) sound.audio.size(), begin = juce::jlimit (0, size, m.start - 256);
    const int stop = juce::jlimit (begin, size, std::min ({ m.next, m.start + std::max (m.length, samples (0.05)), m.start + samples (3.0) }));
    p.x.assign (sound.audio.begin() + begin, sound.audio.begin() + stop);
    p.start = m.start - begin;
    p.moment = m;
    if (p.length() < 2) p.x.resize ((size_t) p.start + 2, 0.0f);
    return p;
}

// From 0 to 60% the sound is pulled into the drum's range; above that it's held to it more strictly.
double pullFor (const Shape& s) { return ramp (s.drumness, 0.0, 0.6); }

// Where to start playing for it to hit: the sound has arrived within 6 ms of being heard. Slowed down, a
// swell takes longer, so it starts closer to the top.
int attackOf (const Part& p, double speed)
{
    constexpr int block = 88;
    const int last = std::min (p.length(), samples (0.25)) - block;
    double most = 0.0;
    const auto level = [&] (int s) { return dsp::rms (p.x.data() + p.start + s, block); };
    for (int s = 0; s <= last; s += block / 2) most = std::max (most, level (s));
    int rises = -1;
    for (int s = 0; s <= last; s += block / 2)
    {
        if (rises < 0 && level (s) > 0.4 * most) rises = std::max (0, s - block / 2);
        if (level (s) > 0.8 * most) return p.start + std::max (rises, s - samples (0.006 * speed));
    }
    return p.start;
}

// Its strongest low tone: what becomes the drum's pitch. The sound's pitch when it clearly has one.
double root (const Part& p)
{
    constexpr int order = 14, size = 1 << order;
    static const juce::dsp::FFT fft (order);
    const int from = attackOf (p, 1.0), n = std::min ((int) p.x.size() - from, 4096);
    Buffer b ((size_t) size * 2, 0.0f);
    for (int i = 0; i < n && from + i < (int) p.x.size(); ++i) b[(size_t) i] = p.x[(size_t) (from + i)] * (float) (0.5 - 0.5 * std::cos (2.0 * dsp::pi * (i + 0.5) / n));
    fft.performFrequencyOnlyForwardTransform (b.data(), true);
    const auto strength = [&] (int k) { return b[(size_t) k] * std::pow (k * workRate / size, -0.66); };
    int best = 1;
    double top = 0.0;
    const double lowest = std::max (45.0, workRate / (2.0 * n)); // half a wave of it, at least
    for (int k = (int) (lowest * size / workRate) + 1; k < (int) (std::max (5000.0, 2.0 * lowest) * size / workRate); ++k)
        if (strength (k) > top) { top = strength (k); best = k; }
    if (top <= 0.0) return 200.0;
    if (p.moment.tonality > 0.6f && p.moment.pitch > 40.0f)
    {
        const int k = juce::roundToInt (p.moment.pitch * size / workRate);
        for (int i = std::max (1, k - 3); i <= k + 3; ++i)
            if (strength (i) > 0.12 * top) return p.moment.pitch;
    }
    return best * workRate / size;
}

//==============================================================================
// The recording itself, from its hit on: one straight read at one speed, up to where it ends. What it does
// in that time, its attack, wobble, rattle and fade, is what you hear.
Buffer take (const Part& p, double speed, double seconds)
{
    const int from = attackOf (p, speed), lead = samples (0.0008); // (a little of what's before, so it doesn't start with a click)
    auto y = dsp::readResampled (p.x, from - lead * speed, speed, samples (seconds) + lead);
    for (int i = 0; i < std::min (lead, (int) y.size()); ++i) y[(size_t) i] *= (float) i / (float) lead;
    const int there = std::min ((int) y.size(), lead + (int) ((double) (p.x.size() - (size_t) from) / speed)), fade = std::max (1, std::min (there * 2 / 5, samples (0.05)));
    for (int i = there - fade; i < (int) y.size(); ++i) y[(size_t) i] *= (float) (1.0 - ramp (i, there - fade, there));
    return y;
}

// Turns it down wherever it's louder than `curve` (1 at the start) allows, and nowhere else: a sound that
// dies away by itself keeps its own way of doing so.
template <typename Curve>
void under (Buffer& x, double release, Curve&& curve)
{
    const int n = (int) x.size();
    const float fall = (float) std::exp (-1.0 / (release * workRate));
    Buffer level ((size_t) n);
    float now = 0.0f, top = 1.0e-7f;
    for (int i = 0; i < n; ++i)
    {
        now = std::max (std::abs (x[(size_t) i]), now * fall);
        level[(size_t) i] = now;
        if (i < samples (0.03)) top = std::max (top, now);
    }
    const double follow = 1.0 - std::exp (-1.0 / (0.002 * workRate));
    double gain = 1.0;
    for (int i = 0; i < n; ++i)
    {
        const double allowed = curve (i / workRate) * top;
        gain += (std::min (1.0, allowed / std::max (1.0e-7f, level[(size_t) i])) - gain) * follow;
        x[(size_t) i] *= (float) gain;
    }
}

// How things that were hit die away: fast at first, then slower. 60 dB down after about `t60`.
double fall (double t, double t60) { return 0.6 * decay (t, 0.55 * t60) + 0.4 * decay (t, 1.15 * t60); }

Buffer lowPassed (Buffer x, double freq)
{
    const float k = (float) (1.0 - std::exp (-2.0 * dsp::pi * freq / workRate));
    for (int pass = 0; pass < 2; ++pass)
    {
        float y = 0.0f;
        for (auto& v : x) v = y += k * (v - y);
    }
    return x;
}

// The highs of anything that's hit are gone before its lows.
void fadeOut (Buffer& x, double split, double lows, double highs, double pull)
{
    auto low = lowPassed (x, split);
    for (size_t i = 0; i < x.size(); ++i) x[i] -= low[i];
    under (low, 0.02, [&] (double t) { return std::pow (fall (t, lows), pull); });
    under (x, 0.006, [&] (double t) { return std::pow (fall (t, highs), pull); });
    addTo (x, low, 1.0);
}

// Things that ring when they're hit: every mode is a resonance that the sound sets going. What the sound
// does (one knock, a rattle, a scrape) is how they're played.
struct Mode { double hz, t60, gain; };
Buffer ring (const Buffer& hit, const std::vector<Mode>& modes, double seconds)
{
    using Lanes = juce::dsp::SIMDRegister<float>; // a few modes at a time
    constexpr size_t lanes = Lanes::SIMDNumElements;
    Buffer out ((size_t) samples (seconds), 0.0f);
    const int n = (int) out.size(), driven = std::min (n, (int) hit.size());
    for (size_t first = 0; first < modes.size(); first += lanes)
    {
        Lanes a1 (0.0f), a2 (0.0f), b (0.0f), y1 (0.0f), y2 (0.0f);
        double longest = 0.0;
        for (size_t k = 0; k < lanes && first + k < modes.size(); ++k)
        {
            const auto& m = modes[first + k];
            if (m.hz > 0.45 * workRate) continue;
            const double pole = std::exp (-6.9078 / (m.t60 * workRate)), w = 2.0 * dsp::pi * m.hz / workRate;
            a1.set (k, (float) (2.0 * pole * std::cos (w)));
            a2.set (k, (float) (-pole * pole));
            b.set (k, (float) (m.gain * std::sin (w)));
            longest = std::max (longest, m.t60);
        }
        const int last = std::min (n, driven + samples (longest * 1.1));
        for (int i = 0; i < last; ++i)
        {
            auto y = a1 * y1 + a2 * y2;
            if (i < driven) y += b * hit[(size_t) i];
            y2 = y1; y1 = y;
            out[(size_t) i] += y.sum();
        }
    }
    return out;
}

// The push a sound gives: itself, and how suddenly it gets loud. That has lows even when the sound has none.
Buffer push (const Buffer& x, double seconds)
{
    Buffer y (x.begin(), x.begin() + std::min<std::ptrdiff_t> ((std::ptrdiff_t) x.size(), samples (seconds * 1.5)));
    auto loud = y;
    for (auto& v : loud) v = std::abs (v);
    loud = lowPassed (loud, 400.0);
    for (size_t i = 0; i < y.size(); ++i) y[i] = (float) ((0.6 * y[i] + 1.4 * loud[i]) * decay (i / workRate, seconds));
    return y;
}

// A drum's skin: where a round membrane rings, moved a little towards the tones the recording has.
Buffer skin (const Buffer& hit, double hz, double t60, double damping, dsp::Random& random)
{
    static constexpr double ratio[] = { 1.0, 1.52, 2.02, 2.30, 2.57, 2.95, 3.48, 4.05 };
    std::vector<Mode> modes;
    for (int i = 0; i < 8; ++i)
        modes.push_back ({ hz * ratio[i] * (i == 0 ? 1.0 : 1.0 + 0.05 * random.bipolar()), t60 / std::pow (ratio[i], damping), (i == 0 ? 1.0 : 0.55 * (0.5 + random.uniform())) / std::pow (ratio[i], 0.9) });
    auto y = ring (push (hit, 0.05), modes, t60 * 1.1);
    normalise (y);
    return y;
}

// Metal, or a snare's wires: very many resonances, close together. Only the first `touch` seconds of the
// sound hit them; a longer touch lets its own tones through.
Buffer metal (const Buffer& hit, double touch, double from, double to, double t60, double seconds, int count, dsp::Random& random)
{
    std::vector<Mode> modes;
    for (int i = 0; i < count; ++i)
    {
        const double hz = from + (to - from) * (i + random.uniform()) / count;
        modes.push_back ({ hz, t60 * std::pow (from / hz, 0.45) * (0.8 + 0.4 * random.uniform()), random.bipolar() });
    }
    Buffer y (hit.begin(), hit.begin() + std::min<std::ptrdiff_t> ((std::ptrdiff_t) hit.size(), samples (touch * 1.5)));
    for (size_t i = 0; i < y.size(); ++i) y[i] *= (float) decay (i / workRate, touch);
    y = ring (y, modes, seconds);
    normalise (y);
    return y;
}

// `x` as heard through `r`: every bit of the one sets off all of the other.
Buffer through (const Buffer& x, const Buffer& r)
{
    const size_t length = x.size() + r.size();
    int order = 1;
    while ((size_t) 1 << order < length) ++order;
    const juce::dsp::FFT fft (order);
    const size_t size = (size_t) 1 << order;
    Buffer a (size * 2, 0.0f), b (size * 2, 0.0f);
    std::copy (x.begin(), x.end(), a.begin());
    std::copy (r.begin(), r.end(), b.begin());
    fft.performRealOnlyForwardTransform (a.data());
    fft.performRealOnlyForwardTransform (b.data());
    for (size_t k = 0; k < size; ++k)
    {
        const std::complex<float> v = std::complex<float> (a[2 * k], a[2 * k + 1]) * std::complex<float> (b[2 * k], b[2 * k + 1]);
        a[2 * k] = v.real();
        a[2 * k + 1] = v.imag();
    }
    fft.performRealOnlyInverseTransform (a.data());
    a.resize (length);
    return a;
}

// Snare wires, or skin on skin: they rattle without any order and never quite evenly, in the colour of the
// very first moment of the sound.
Buffer rattle (const Buffer& hit, double t60, double seconds, dsp::Random& random)
{
    Buffer loose ((size_t) samples (seconds)), uneven (loose.size());
    for (auto& v : uneven) v = (float) random.bipolar();
    uneven = lowPassed (uneven, 45.0);
    const double usually = std::max (1.0e-9, dsp::rms (uneven.data(), (int) uneven.size()));
    for (size_t i = 0; i < loose.size(); ++i) loose[i] = (float) (random.bipolar() * fall (i / workRate, t60) * std::max (0.2, 1.0 + 0.3 * uneven[i] / usually));
    Buffer first (hit.begin(), hit.begin() + std::min<std::ptrdiff_t> ((std::ptrdiff_t) hit.size(), samples (0.0015)));
    shape (first, [&] (double t) { return decay (t, 0.001); });
    auto y = through (first, loose);
    y.resize (loose.size());
    normalise (y);
    return y;
}

// A small wooden room, worked out from the way sound bounces between its walls. Without the sound itself.
const Buffer& room()
{
    static const Buffer made = []
    {
        constexpr double size[] = { 4.3, 3.4, 2.6 }, source[] = { 1.3, 1.9, 0.7 }, mic[] = { 2.9, 1.2, 1.4 };
        constexpr int most = 14;
        std::vector<Buffer> bounces ((size_t) most * 3 + 4, Buffer ((size_t) samples (0.28), 0.0f));
        for (int x = -most; x <= most; ++x)
            for (int y = -most; y <= most; ++y)
                for (int z = -most; z <= most; ++z)
                {
                    const int n = std::abs (x) + std::abs (y) + std::abs (z);
                    if (n == 0) continue;
                    const auto away = [&] (int axis, int k) { return (k % 2 == 0 ? k * size[axis] + source[axis] : (k + 1) * size[axis] - source[axis]) - mic[axis]; };
                    const double d = std::sqrt (away (0, x) * away (0, x) + away (1, y) * away (1, y) + away (2, z) * away (2, z)), at = (d - 1.8) / 343.0 * workRate;
                    if (at < 0.0 || n >= (int) bounces.size() || (int) at + 1 >= samples (0.28)) continue;
                    auto& b = bounces[(size_t) n];
                    const float f = (float) (at - (int) at), gain = (float) ((n % 2 == 0 ? 1.0 : -1.0) * std::pow (0.80, n) / d);
                    b[(size_t) at] += gain * (1.0f - f);
                    b[(size_t) at + 1] += gain * f;
                }
        // Every wall takes some of the highs.
        Buffer all ((size_t) samples (0.28), 0.0f);
        for (size_t n = bounces.size(); n-- > 1;)
        {
            float y = 0.0f;
            for (size_t i = 0; i < all.size(); ++i) all[i] = y += 0.62f * (all[i] + bounces[n][i] - y);
        }
        dsp::highPass (all, 160.0, workRate);
        double e = 0.0;
        for (size_t i = 0; i < all.size(); ++i) { all[i] *= (float) (1.0 - ramp (i / workRate, 0.18, 0.28)); e += all[i] * all[i]; }
        for (auto& v : all) v *= (float) (1.0 / std::sqrt (e));
        return all;
    }();
    return made;
}

//==============================================================================
// How the recording is played for each drum, and what it plays on.
struct Way
{
    double lowest;            // Hz: its root is put between this and an octave higher, by whole octaves...
    double slowest, fastest;  // ...but never played slower or faster than this: beyond that it stops sounding real
    double darkest, brightest; // for drums without a pitch: Hz, how bright it may be
    double room;              // how much of the room you hear
};
constexpr Way ways[numDrums] = {
    { 42.0, 0.25, 2.0, 0.0, 0.0, 0.07 },        // kick
    { 150.0, 0.5, 2.0, 2600.0, 5000.0, 0.16 },  // snare; its brightness is the wires'
    { 0.0, 0.5, 2.0, 950.0, 4200.0, 0.30 },    // clap
    { 0.0, 1.0, 4.0, 5600.0, 12000.0, 0.05 },   // closed hat
    { 0.0, 1.0, 4.0, 5600.0, 12000.0, 0.07 },   // open hat
    { 90.0, 0.25, 2.0, 0.0, 0.0, 0.12 },        // tom
    { 290.0, 0.5, 2.0, 0.0, 0.0, 0.14 },        // perc
    { 0.0, 0.5, 4.0, 4200.0, 9000.0, 0.10 },    // crash
};

double folded (double pitch, double lowest)
{
    while (pitch >= lowest * 2.0) pitch /= 2.0;
    while (pitch < lowest) pitch *= 2.0;
    return pitch;
}

double pitchedSpeed (double own, const Way& way, double pull)
{
    double speed = folded (own, way.lowest) / own;
    while (speed < way.slowest * 0.99) speed *= 2.0;
    while (speed > way.fastest * 1.01) speed /= 2.0;
    return std::pow (speed, pull);
}

double brightSpeed (const Moment& m, const Way& way, double pull)
{
    const double c = std::max (60.0f, m.centroid);
    return std::pow (juce::jlimit (way.slowest, way.fastest, c < way.darkest ? way.darkest / c : c > way.brightest ? way.brightest / c : 1.0), pull);
}

//==============================================================================
// How loud real drums are per octave, 31 Hz to 16 kHz, in dB below the whole drum: the range that three
// out of five samples of each kind fall in, and the middle.
constexpr int octaves = 10;
struct Usual { double low[octaves], middle[octaves], high[octaves]; };
constexpr Usual usual[numDrums] = {
    { { -30,  -6, -11, -19, -27, -34, -37, -39, -42, -60 }, { -23,  -3,  -5,  -9, -20, -28, -30, -31, -33, -46 }, { -15,  -1,  -3,  -7, -16, -22, -24, -25, -27, -34 } }, // kick
    { { -40, -31, -16,  -8, -14, -20, -20, -18, -17, -27 }, { -28, -25,  -8,  -5, -11, -18, -18, -16, -14, -20 }, { -24, -22,  -3,  -2,  -7, -12, -11,  -8,  -8, -14 } }, // snare
    { { -50, -40, -36, -27, -15,  -7,  -7, -13, -17, -30 }, { -44, -33, -27, -19, -10,  -5,  -5, -10, -13, -25 }, { -38, -30, -24, -14,  -7,  -3,  -3,  -7,  -9, -16 } }, // clap
    { { -60, -48, -38, -32, -30, -29, -26, -16,  -7, -10 }, { -45, -38, -32, -27, -23, -23, -19, -11,  -4,  -5 }, { -38, -32, -25, -20, -17, -17, -13,  -6,  -2,  -2 } }, // closed hat
    { { -60, -56, -50, -45, -38, -31, -26, -15,  -5,  -8 }, { -47, -42, -38, -29, -24, -22, -18,  -9,  -3,  -6 }, { -41, -34, -31, -24, -18, -17, -13,  -6,  -2,  -3 } }, // open hat
    { { -40, -27,  -8, -14, -20, -26, -32, -37, -40, -56 }, { -26, -14,  -2,  -8, -16, -23, -28, -31, -32, -44 }, { -20,  -3,  -1,  -3, -10, -16, -20, -24, -26, -34 } }, // tom
    { { -45, -38, -30, -24, -18, -16, -21, -30, -38, -50 }, { -30, -26, -19, -13,  -9,  -9, -14, -20, -26, -42 }, { -20, -16, -10,  -5,  -3,  -3,  -6, -11, -16, -26 } }, // perc
    { { -60, -56, -52, -46, -36, -27, -18, -11,  -5, -14 }, { -49, -42, -40, -34, -24, -20, -15,  -8,  -3,  -9 }, { -44, -34, -32, -26, -16, -14, -10,  -5,  -2,  -6 } }, // crash
};
double centre (int octave) { return 31.25 * (1 << octave); }

// A sound's energy in narrow bands, to work out what an equaliser would do to it without doing it.
struct Spectrum
{
    static constexpr int perOctave = 6, count = octaves * perOctave;
    static double freq (int band) { return centre (0) * std::pow (2.0, (band + 0.5) / perOctave - 0.5); }

    explicit Spectrum (const Buffer& x)
    {
        constexpr int order = 15, size = 1 << order;
        static const juce::dsp::FFT fft (order);
        Buffer b ((size_t) size * 2, 0.0f);
        std::copy (x.begin(), x.begin() + std::min<std::ptrdiff_t> (size, (std::ptrdiff_t) x.size()), b.begin());
        fft.performFrequencyOnlyForwardTransform (b.data(), true);
        for (int band = 0; band < count; ++band)
        {
            const auto edge = [&] (double at) { return std::min (size / 2, (int) std::ceil (centre (0) * std::pow (2.0, at / perOctave - 0.5) * size / workRate)); };
            for (int k = edge (band); k < edge (band + 1); ++k) energy[(size_t) band] += (double) b[(size_t) k] * b[(size_t) k];
        }
    }

    // Per octave, in dB below the whole, after an equaliser with these gains.
    std::array<double, octaves> levels (const std::array<double, octaves>& gain) const
    {
        std::array<dsp::Filter, octaves> f;
        for (int o = 0; o < octaves; ++o) f[(size_t) o] = band (o, gain[(size_t) o]);
        std::array<double, octaves> out {};
        double all = 1.0e-20;
        for (int i = 0; i < count; ++i)
        {
            double db = 0.0;
            for (auto& filter : f) db += filter.gainDb (freq (i), workRate);
            const double e = energy[(size_t) i] * std::pow (10.0, db / 10.0);
            out[(size_t) (i / perOctave)] += e;
            all += e;
        }
        for (auto& o : out) o = 10.0 * std::log10 (o / all + 1.0e-9);
        return out;
    }

    static dsp::Filter band (int octave, double gainDb) { return dsp::Filter::make (dsp::Filter::Kind::bell, centre (octave), 1.2, gainDb, workRate); }

    std::array<double, count> energy {};
};

// Turns octaves up or down only as far as needed to get within what's usual for this drum. `strictness`
// 1 is halfway from those limits to the middle, 0 leaves twice the room.
void fit (Buffer& x, Drum drum, double strictness, double pull)
{
    const auto& u = usual[(size_t) drum];
    const double space = mix (1.75, 0.5, strictness);
    const auto lowest = [&] (int o) { return u.middle[o] + (u.low[o] - u.middle[o]) * space; };
    const auto highest = [&] (int o) { return std::min (0.0, u.middle[o] + (u.high[o] - u.middle[o]) * space); };

    const Spectrum spectrum (x);
    std::array<double, octaves> gain {};
    for (int pass = 0; pass < 6; ++pass)
    {
        const auto levels = spectrum.levels (gain);
        for (int o = 0; o < octaves; ++o)
        {
            const double l = levels[(size_t) o];
            const double change = l > highest (o) ? highest (o) - l : l < lowest (o) && u.middle[o] > -34.0 ? lowest (o) - l : 0.0;
            gain[(size_t) o] = juce::jlimit (-30.0, 12.0, gain[(size_t) o] + change * 0.8);
        }
    }
    for (auto& g : gain) g *= pull;
    for (int o = 0; o < octaves; ++o)
        if (std::abs (gain[(size_t) o]) > 0.2) Spectrum::band (o, gain[(size_t) o]).apply (x);

    // Highs the recording doesn't have (many phones stop at 8 kHz) are made from the octave below them, the
    // way an exciter in a studio does it: bent, a wave gets overtones that move exactly as it does.
    const auto levels = spectrum.levels (gain);
    for (int o = 5; o < octaves; ++o)
        if (const double missing = lowest (o) - levels[(size_t) o]; missing > 2.0 && u.middle[o] > -34.0)
        {
            using F = dsp::Filter;
            auto band = x;
            F::make (F::Kind::band, centre (o - 1), 1.0, 0.0, workRate).apply (band);
            const double before = std::max (1.0e-9, dsp::rms (band.data(), (int) band.size()));
            for (auto& v : band) v = (float) (std::abs (v) * std::sqrt (std::abs (v) / before));
            for (int i = 0; i < 2; ++i) F::make (F::Kind::band, centre (o), 1.0, 0.0, workRate).apply (band);
            const double now = dsp::rms (band.data(), (int) band.size()), all = dsp::rms (x.data(), (int) x.size());
            if (now > 1.0e-9) addTo (x, band, pull * all * dsp::toGain (lowest (o)) / now);
        }
}
} // namespace

std::array<dsp::Filter, 3> DrumMaker::filters (const Tone& tone)
{
    using F = dsp::Filter;
    const auto& p = tone.points;
    return { F::make (F::Kind::lowShelf, p[0].hz, 0.8, p[0].db, workRate), F::make (F::Kind::bell, p[1].hz, 0.9, p[1].db, workRate), F::make (F::Kind::highShelf, p[2].hz, 0.8, p[2].db, workRate) };
}

double DrumMaker::speed (const Sound& sound, const Moment& moment, Drum drum, Shape settings)
{
    const auto& way = ways[(size_t) drum];
    const double tune = std::pow (2.0, settings.tune / 12.0), pull = pullFor (settings);
    return tune * (way.lowest > 0.0 ? pitchedSpeed (root (cut (sound, moment)), way, pull) : brightSpeed (moment, way, pull));
}

std::vector<float> DrumMaker::make (const Sound& sound, const Moment& moment, Drum drum, Shape settings)
{
    const auto p = cut (sound, moment);
    const auto& way = ways[(size_t) drum];
    const double amount = juce::jlimit (0.0, 1.0, (double) settings.drumness);
    const double pull = pullFor (settings), strictness = ramp (amount, 0.4, 1.0);
    const double tune = std::pow (2.0, settings.tune / 12.0);
    dsp::Random random ((uint64_t) (moment.start + 1) * 31 + (uint64_t) drum);

    // A sound that rings long makes a drum that rings long, a dry tick a dry one.
    static constexpr double usualLength[numDrums] = { 0.38, 0.34, 0.20, 0.22, 0.80, 0.62, 0.22, 2.0 };
    const double own = juce::jlimit (0.03, 1.5, moment.length / workRate);
    const double longer = juce::jlimit (0.2, 4.0, (double) settings.length);
    const double seconds = usualLength[(size_t) drum] * juce::jlimit (0.45, 1.9, std::pow (own / 0.22, 0.5)) * longer * (drum == Drum::crash ? 0.8 : 1.0);
    const double whole = seconds * 1.15 + 0.03;
    const double pitch = way.lowest > 0.0 ? root (p) : 0.0;
    const double speed = tune * (way.lowest > 0.0 ? pitchedSpeed (pitch, way, pull) : brightSpeed (moment, way, pull));
    const double body = way.lowest > 0.0 ? folded (pitch, way.lowest) * tune : 0.0; // where its skin rings
    const double bright = juce::jlimit (0.0, 1.0, std::log (std::max (60.0f, moment.centroid) / 300.0) / std::log (16.0)); // dull 0, sharp 1
    const double helped = pull * mix (0.7, 1.3, strictness); // how much of the skin or the metal is heard

    // A clear tone in a rattle or a splash whistles: then what it sets ringing is heard more than the tone itself.
    const double tonal = pull * juce::jlimit (0.0, 1.0, 1.0 - 1.1 * moment.noisiness), plainly = 1.0 - 0.7 * tonal;

    auto made = take (p, speed, whole);
    normalise (made);

    // How much of it is already below `freq`, 0..1: what's missing there comes from the skin.
    const auto lows = [&] (const Buffer& x, double freq)
    {
        const auto low = lowPassed (x, freq);
        return juce::jlimit (0.0, 1.0, dsp::rms (low.data(), std::min ((int) low.size(), samples (0.1))) / std::max (1.0e-9, dsp::rms (x.data(), std::min ((int) x.size(), samples (0.1)))));
    };
    // The same hit at (nearly) its own speed, for a slowed down drum's attack.
    const auto stick = [&] (double above, double time, double air)
    {
        auto y = take (p, juce::jlimit (0.7, 1.5, 2500.0 / std::max (60.0f, moment.centroid)), 0.03 + 0.2 * longer);
        dsp::highPass (y, above, workRate);
        under (y, 0.003, [&] (double t) { return (1.0 - air) * decay (t, time) + air * decay (t, 0.2 * longer); });
        normalise (y);
        return y;
    };
    switch (drum)
    {
        case Drum::kick:
        case Drum::tom:
        {
            const bool kick = drum == Drum::kick;
            const auto hit = made;
            const double had = lows (hit, body * 1.5);
            fadeOut (made, kick ? 220.0 : 500.0, seconds, seconds * (kick ? mix (0.2, 0.6, bright) : 0.5), pull);
            if (kick) dsp::Filter::make (dsp::Filter::Kind::highShelf, 350.0, 0.7, mix (mix (-6.0, -1.0, bright), -14.0, strictness * strictness) * pull, workRate).apply (made);
            else dsp::highPass (made, 75.0 * pull * tune + 5.0, workRate);
            normalise (made);
            addTo (made, skin (hit, body, seconds * (kick ? mix (1.15, 0.6, bright) : mix (2.6, 1.8, bright)), kick ? mix (2.2, 1.3, bright) : mix (1.6, 0.9, bright), random), helped * (kick ? 1.35 : 1.1) * (1.0 - 0.8 * had));
            addTo (made, stick (kick ? 900.0 : 700.0, 0.03, 0.45), pull * mix (0.05, 0.18, bright) * mix (1.0, 0.6, strictness));
            break;
        }
        case Drum::snare:
        {
            const auto hit = made;
            fadeOut (made, 450.0, seconds * 0.8, seconds * 0.35, pull);
            dsp::Filter::make (dsp::Filter::Kind::highShelf, 700.0, 0.7, -6.0 * pull, workRate).apply (made);
            normalise (made);
            addTo (made, skin (hit, body, seconds * mix (1.0, 0.6, bright), mix (1.2, 0.5, bright), random), helped * 1.3 * (1.0 - 0.7 * lows (hit, body * 1.6)));
            // The wires under it: the hit once more, brighter, and what it sets rattling.
            const double quicker = brightSpeed (moment, { 0.0, 0.5, 4.0, way.darkest, way.brightest, 0.0 }, pull) * tune;
            auto wires = take (p, quicker, whole);
            for (int i = 0; i < 2; ++i) dsp::highPass (wires, 1300.0 * pull + 20.0, workRate);
            const auto loose = rattle (wires, std::max (0.32 * longer, seconds * 0.9), std::max (whole, 0.4 * longer), random);
            under (wires, 0.004, [&] (double t) { return std::pow (fall (t, seconds * 0.9) * std::min (1.0, 0.35 + t / 0.006), pull); }); // (they answer a moment later)
            normalise (wires);
            for (auto& v : wires) v *= (float) plainly;
            addTo (wires, loose, 1.5 * helped);
            normalise (wires);
            addTo (made, wires, 1.1 * pull);
            break;
        }
        case Drum::clap:
        {
            // A few people, never quite together and never quite the same. A dull, long sound makes a loose,
            // slow clap, a sharp, short one a tight clap.
            const double loose = juce::jlimit (0.0, 1.0, 0.5 * (1.0 - bright) + 0.5 * std::log2 (own / 0.05) / 4.0);
            const auto one = [&] (double detune, double time)
            {
                auto y = take (p, speed * std::pow (2.0, detune * pull), time * 1.2 + 0.03);
                dsp::highPass (y, 20.0 + 380.0 * pull, workRate);
                under (y, 0.004, [&] (double t) { return std::pow (fall (t, time), pull); });
                normalise (y);
                // Skin on skin.
                const auto clapped = rattle (y, time, time * 1.2 + 0.01, random);
                for (auto& v : y) v *= (float) plainly;
                addTo (y, clapped, 0.95 * helped);
                normalise (y);
                return y;
            };
            made = one (0.0, seconds * mix (0.40, 1.25, loose));
            const int hands = 3 + juce::roundToInt (1.5 * loose + random.uniform());
            Buffer all;
            double at = 0.0;
            for (int i = 0; i < hands; ++i)
            {
                const bool last = i == hands - 1;
                // (One at a time: compilers differ in which argument they work out first, and a Mac has to make the
                // same drum as Windows.)
                const double detune = 0.14 * random.bipolar();
                const double time = mix (0.013, 0.032, loose) * (0.8 + 0.4 * random.uniform());
                const auto hand = last ? made : one (detune, time);
                Buffer later ((size_t) samples (at), 0.0f);
                later.insert (later.end(), hand.begin(), hand.end());
                addTo (all, later, last ? 1.0 : pull * (0.65 + 0.35 * random.uniform()));
                at += pull * mix (0.008, 0.015, loose) * (0.75 + 0.5 * random.uniform());
            }
            made = std::move (all);
            break;
        }
        case Drum::closedHat:
        case Drum::openHat:
        case Drum::crash:
        {
            const bool crash = drum == Drum::crash, open = drum == Drum::openHat;
            const auto shuts = [&] (double t) { return open ? 1.0 - ramp (t, seconds * 0.55, seconds * 0.95) : 1.0; };
            dsp::highPass (made, mix (20.0, crash ? 250.0 : 1200.0, pull), workRate);
            const double time = seconds * (open ? 3.4 : crash ? 1.0 : 1.25);
            // What it's hit against keeps ringing when the sound itself is already over.
            const double lasts = juce::jlimit (0.0, 1.0, own / speed / (0.7 * seconds));
            auto ringing = metal (made, crash ? 0.07 : 0.03, crash ? 900.0 : 2600.0, 15500.0, time * (crash ? 1.2 : 1.0), whole, crash ? 900 : 720, random);
            under (made, 0.005, [&] (double t) { return std::pow (fall (t, time) * shuts (t), pull); });
            normalise (made);
            for (auto& v : made) v *= (float) plainly;
            shape (ringing, shuts);
            addTo (made, ringing, helped * std::max (mix (1.8, 0.35, lasts), 0.9 * tonal));
            break;
        }
        case Drum::perc:
        {
            fadeOut (made, 1500.0, seconds, seconds * 0.7, pull);
            normalise (made);
            addTo (made, stick (900.0, 0.015, 0.2), 0.15 * pull);
            break;
        }
    }
    normalise (made);
    fit (made, drum, strictness, pull);

    if (way.room * pull > 0.001)
    {
        const double dry = dsp::rms (made.data(), (int) made.size()) * std::sqrt ((double) made.size());
        auto wet = through (made, room());
        const double e = dsp::rms (wet.data(), (int) wet.size()) * std::sqrt ((double) wet.size());
        addTo (made, wet, way.room * 1.6 * pull * dry / std::max (1.0e-9, e));
    }

    // Low settings: the bit of sound as it was, for as long as it lasts.
    if (const double plain = 1.0 - ramp (amount, 0.0, 0.35); plain > 0.001)
    {
        const double lasting = std::max (0.002, p.length() / workRate / tune);
        auto original = dsp::readResampled (p.x, p.start, tune, samples (std::min (lasting, 3.0)));
        const double fade = std::min (0.03, lasting * 0.3), end = original.size() / workRate;
        shape (original, [&] (double t) { return std::pow (decay (t, 2.0 * longer), std::max (0.0, 1.0 - longer)) * std::min (1.0, (end - t) / fade); });
        normalise (original);
        normalise (made);
        for (auto& v : made) v *= (float) std::sqrt (1.0 - plain);
        addTo (made, original, std::sqrt (plain));
    }

    for (auto& f : filters (settings.tone)) f.apply (made);

    // Glue: a little saturation, more for the drums that are meant to punch.
    dsp::highPass (made, drum == Drum::kick ? 32.0 : 40.0, workRate);
    const double drive = drum == Drum::kick ? 1.1 : drum == Drum::snare || drum == Drum::tom || drum == Drum::clap ? 0.9 : 0.4;
    const float top = std::max (1.0e-6f, dsp::peak (made));
    const double push = drive * amount + 0.05;
    for (auto& v : made) v = (float) (std::tanh (v / top * push) / std::tanh (push));

    // Ends where it's 60 dB down, with a short fade so it never clicks.
    int end = (int) made.size();
    while (end > samples (0.02) && std::abs (made[(size_t) end - 1]) < 0.001f) --end;
    made.resize ((size_t) end);
    const int fade = std::min (end, samples (0.004));
    for (int i = 0; i < fade; ++i) made[(size_t) (end - 1 - i)] *= (float) i / (float) fade;
    const float level = dsp::toGain (info (drum).peakDb) / std::max (1.0e-6f, dsp::peak (made));
    for (auto& v : made) v *= level;
    return made;
}
} // namespace atd
