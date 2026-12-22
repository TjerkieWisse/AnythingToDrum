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

// The start of its loudest `window` samples, moved to where the wave next rises through zero, so a
// drum begins with a push. Only looks at the first quarter of a second: a drum starts with its hit.
int loudestSpot (const Part& p, int window)
{
    const int last = std::min (p.length() - window, samples (0.25));
    int best = p.start;
    double most = -1.0;
    for (int s = 0; s <= std::max (0, last); s += 32)
    {
        const double e = dsp::rms (p.x.data() + p.start + s, std::min (window, p.length() - s));
        if (e > most * 1.06) { most = e; best = p.start + s; }
    }
    const int limit = std::min ((int) p.x.size() - 1, best + std::min (window / 2, samples (0.01)));
    for (int i = best; i < limit; ++i)
        if (p.x[(size_t) i] <= 0.0f && p.x[(size_t) i + 1] > 0.0f) return i;
    return best;
}

// Its strongest low tone: what becomes the drum's pitch. The sound's pitch when it clearly has one.
double root (const Part& p)
{
    constexpr int order = 14, size = 1 << order;
    static const juce::dsp::FFT fft (order);
    const int n = std::min (p.length(), 4096), from = loudestSpot (p, n);
    Buffer b ((size_t) size * 2, 0.0f);
    for (int i = 0; i < n && from + i < (int) p.x.size(); ++i) b[(size_t) i] = p.x[(size_t) (from + i)] * (float) (0.5 - 0.5 * std::cos (2.0 * dsp::pi * (i + 0.5) / n));
    fft.performFrequencyOnlyForwardTransform (b.data(), true);
    const auto strength = [&] (int k) { return b[(size_t) k] * std::pow (k * workRate / size, -0.66); };
    int best = 1;
    double top = 0.0;
    // (Read there and back, a short bit can't sound lower than half a wave of its own length.)
    const double lowest = std::max (45.0, workRate / (2.0 * p.length()));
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

// Reads on and on from `from`: to the end, back again, and so on, so there's never a jump.
Buffer thereAndBack (const Buffer& x, int from, int count)
{
    const int n = std::max (1, (int) x.size() - from);
    Buffer out ((size_t) count);
    for (int i = 0; i < count; ++i)
    {
        const int k = i % (2 * n);
        out[(size_t) i] = x[(size_t) std::min ((int) x.size() - 1, from + (k < n ? k : 2 * n - 1 - k))];
    }
    return out;
}

// Evens out slow changes in loudness (slower than `window` seconds); `amount` 1 makes it constant.
void even (Buffer& x, double window, double amount)
{
    const int n = (int) x.size(), half = std::max (1, samples (window / 2.0));
    std::vector<double> sum ((size_t) n + 1, 0.0);
    for (int i = 0; i < n; ++i) sum[(size_t) i + 1] = sum[(size_t) i] + (double) x[(size_t) i] * x[(size_t) i];
    double top = 1.0e-9;
    const auto level = [&] (int i)
    {
        const int a = std::max (0, i - half), b = std::min (n, i + half);
        return std::sqrt ((sum[(size_t) b] - sum[(size_t) a]) / std::max (1, b - a));
    };
    for (int i = 0; i < n; i += half) top = std::max (top, level (i));
    for (int i = 0; i < n; ++i) x[(size_t) i] *= (float) std::pow (std::max (level (i) / top, 0.02), -amount);
}

//==============================================================================
struct Sweep
{
    double depth, time;       // starts this many times higher (on top of its own pitch), and falls in about this time
    double snap = 0.0;        // an extra, very fast fall at the very start: the beater
};

// How much faster (over 1) or slower the sound has to be played for its root to become the drum's pitch:
// whole octaves, to land between `lowest` and an octave above it.
double speedFor (double own, double lowest, double pull)
{
    double pitch = own;
    while (pitch >= lowest * 2.0) pitch /= 2.0;
    while (pitch < lowest) pitch *= 2.0;
    return std::pow (2.0, std::log2 (pitch / own) * pull);
}

// The lowest pitch of the drums that have one, or 0.
double lowestPitch (Drum drum)
{
    static constexpr double lowest[numDrums] = { 38.0, 118.0, 0.0, 0.0, 0.0, 98.0, 290.0, 0.0 };
    return lowest[(size_t) drum];
}

// The sound under a magnifying glass: slowed down until its root is at the drum's pitch.
Buffer makeBody (const Part& p, double lowest, Sweep sweep, double seconds, double focus, double pull, double tune)
{
    const double own = root (p), ratio = speedFor (own, lowest, pull) * tune, target = own * ratio;

    // The fall in pitch is done afterwards, by reading the slowed down sound faster at first.
    const int length = samples (seconds);
    std::vector<double> place ((size_t) length);
    double at = 0.0;
    for (int i = 0; i < length; ++i)
    {
        const double t = i / workRate;
        place[(size_t) i] = at;
        at += 1.0 + pull * (sweep.depth * std::exp (-t / sweep.time) + sweep.snap * std::exp (-t / 0.0025));
    }
    const int count = (int) at + 4, needed = (int) (count * ratio) + 2;
    const int spot = loudestSpot (p, std::min (needed, p.length()));
    auto y = dsp::readResampled (thereAndBack (p.x, spot, needed + (int) (32 * std::max (1.0, ratio))), 0.0, ratio, count);

    // Something without a pitch (wind, a rustle) would only rumble: tune it, like a drum's skin does.
    auto tuned = y;
    dsp::Filter::make (dsp::Filter::Kind::band, target, 6.0, 0.0, workRate).apply (tuned);
    const double loud = std::max (1.0e-9, dsp::rms (y.data(), count)), rings = std::max (1.0e-9, dsp::rms (tuned.data(), count));
    if (const double k = focus * pull * juce::jlimit (0.0, 1.0, (0.65 - rings / loud) / 0.5); k > 0.01)
        for (size_t i = 0; i < y.size(); ++i) y[i] = (float) (y[i] * (1.0 - k) + tuned[i] * k * loud / rings);
    even (y, std::max (0.012, 1.6 / target), 0.85 * pull);

    Buffer out ((size_t) length, 0.0f);
    for (int i = 0; i < length; ++i)
    {
        const int k = (int) place[(size_t) i];
        const double f = place[(size_t) i] - k;
        const auto v = [&] (int j) { return (double) y[(size_t) juce::jlimit (0, count - 1, j)]; };
        const double a = v (k - 1), b = v (k), c = v (k + 1), d = v (k + 2);
        out[(size_t) i] = (float) ((b + 0.5 * f * (c - a + f * (2.0 * a - 5.0 * b + 4.0 * c - d + f * (3.0 * (b - c) + d - a)))) * std::min (1.0, i / 30.0));
    }
    return out;
}

// Highs die away faster than lows: a low-pass that closes, from wide open down to `rest`.
void dampen (Buffer& x, double rest, double time, double pull)
{
    double s1 = 0.0, s2 = 0.0;
    for (size_t i = 0; i < x.size(); ++i)
    {
        const double freq = rest * std::pow (18000.0 / rest, 1.0 - pull * (1.0 - std::exp (-(double) i / workRate / time)));
        const double g = std::tan (dsp::pi * freq / workRate), a = 1.0 / (1.0 + g * (g + 1.4)), in = x[i] - s2;
        const double band = a * (s1 + g * in), low = s2 + g * band;
        s1 = 2.0 * band - s1;
        s2 = 2.0 * low - s2;
        x[i] = (float) low;
    }
}

//==============================================================================
// Makes a piece of the sound last, with an even loudness: overlapping grains, first reading straight
// through it, then from random places in its loud part. The first one starts at full level, so the
// attack stays the sound's own. `broken` 1 uses many tiny grains instead, each a little higher or lower:
// that turns a tone into a rattle that still has its colour.
Buffer sustain (const Buffer& piece, int length, double evenness, double broken, double wander, dsp::Random& random)
{
    const int n = (int) piece.size();
    constexpr int block = 110;
    double loudest = 1.0e-7;
    for (int s = 0; s + block <= n; s += block) loudest = std::max (loudest, dsp::rms (piece.data() + s, block));
    int loudEnd = std::min (n, block);
    for (int s = 0; s + block <= n; s += block)
        if (dsp::rms (piece.data() + s, block) > loudest * 0.063) loudEnd = s + block;

    Buffer out ((size_t) length + 2000, 0.0f);
    const auto grains = [&] (int size, double detune, double amount)
    {
        if (amount <= 0.001) return;
        size = std::max (64, std::min (size, std::max (64, loudEnd)));
        const int step = size / 2;
        for (int at = 0, index = 0; at < length; at += step, ++index)
        {
            const int room = std::max (0, loudEnd - size);
            const bool straight = detune <= 0.0 && at + size <= loudEnd;
            const double read = index == 0 || straight ? at : random.uniform() * room;
            const double speed = index == 0 || detune <= 0.0 ? 1.0 : std::pow (2.0, random.bipolar() * detune);
            const double sign = straight || index == 0 || random.uniform() < 0.5 ? 1.0 : -1.0;
            double energy = 0.0;
            for (int i = 0; i < size; ++i)
                if (const int q = (int) read + i; q < n) energy += (double) piece[(size_t) q] * piece[(size_t) q];
            const double level = std::max (std::sqrt (energy / size), loudest * 0.02) / loudest;
            const double gain = sign * amount * std::pow (level, -evenness);
            for (int i = 0; i < size && at + i < (int) out.size(); ++i)
            {
                const double pos = read + i * speed;
                const int q = (int) pos;
                if (q + 1 >= n) break;
                const double w = index == 0 && i < step ? 1.0 : 0.5 - 0.5 * std::cos (2.0 * dsp::pi * i / size);
                out[(size_t) (at + i)] += (float) (gain * w * mix (piece[(size_t) q], piece[(size_t) q + 1], pos - q));
            }
        }
    };
    grains (1764, 0.0, std::sqrt (1.0 - broken));
    grains (260, wander, std::sqrt (broken) * 0.9);
    grains (410, wander, std::sqrt (broken) * 0.9);
    out.resize ((size_t) length);
    return out;
}

struct Air
{
    double darkest, brightest;  // Hz: how bright such a drum can be
    double rattle;              // how much noise it needs, 0..1
    double wander;              // octaves its grains stray from the sound's own pitches: more is noisier
    double metal = 0.0;         // adds copies at odd pitches: cymbals ring at many at once
};

Air airFor (Drum drum)
{
    if (drum == Drum::snare) return { 3800.0, 8000.0, 0.95, 0.6, 0.5 }; // its rattle
    if (drum == Drum::clap)  return { 1300.0, 3400.0, 0.8, 0.3 };
    if (drum == Drum::crash) return { 4200.0, 9000.0, 0.7, 0.1, 0.9 };
    return { 5600.0, 12000.0, 0.6, 0.1, 0.7 }; // hats
}

double speedFor (const Moment& m, const Air& air, double pull)
{
    const double c = std::max (60.0f, m.centroid);
    return std::pow (2.0, pull * juce::jlimit (-4.0, 4.0, c < air.darkest ? std::log2 (air.darkest / c) : c > air.brightest ? std::log2 (air.brightest / c) : 0.0));
}

Buffer makeAir (const Part& p, const Air& air, double seconds, double pull, double tune, dsp::Random& random)
{
    const double ratio = speedFor (p.moment, air, pull) * tune;
    const int length = samples (seconds);
    const double tonal = 1.0 - juce::jlimit (0.0, 1.0, (double) p.moment.noisiness * 1.1);
    auto make = [&] (double speed)
    {
        // Slowed down, only a bit of it fits in the drum: its loudest.
        const int from = speed < 1.0 ? loudestSpot (p, std::min (p.length(), (int) (length * speed))) : p.start;
        const auto piece = dsp::readResampled (p.x, from, speed, juce::jlimit (64, std::max (64, length), (int) (((double) p.x.size() - from) / speed)));
        const double tooShort = 1.0 - juce::jlimit (0.0, 1.0, piece.size() / (0.06 * workRate));
        auto y = sustain (piece, length, 0.9 * pull, juce::jlimit (0.0, 1.0, std::max (air.rattle * tonal, tooShort) * pull), air.wander, random);
        normalise (y);
        return y;
    };
    auto out = make (ratio);
    if (air.metal * pull > 0.01)
    {
        addTo (out, make (ratio * 1.483), 0.6 * air.metal * pull);
        addTo (out, make (ratio * 0.733), 0.5 * air.metal * pull);
    }
    for (int i = 0; i < std::min (20, (int) out.size()); ++i) out[(size_t) i] *= (float) i / 20.0f;
    normalise (out);
    return out;
}

// The first few milliseconds as they were, or a little brighter: the stick or the beater.
Buffer makeClick (const Part& p, double darkest, double brightest, double above, double time, double pull)
{
    const double c = std::max (60.0f, p.moment.centroid);
    const double octaves = juce::jlimit (-2.0, 3.0, c < darkest ? std::log2 (darkest / c) : c > brightest ? std::log2 (brightest / c) : 0.0);
    const double ratio = std::pow (2.0, octaves * pull);
    auto y = dsp::readResampled (p.x, loudestSpot (p, std::min (p.length(), samples (0.004 * ratio))), ratio, samples (time * 1.2));
    dsp::highPass (y, above, workRate);
    shape (y, [&] (double t) { return std::min (1.0, t / 0.0002) * decay (t, time); });
    normalise (y);
    return y;
}

//==============================================================================
// How loud real drums are per octave, 31 Hz to 16 kHz, in dB below the whole drum: the range that three
// out of five samples of each kind fall in, and the middle.
constexpr int octaves = 10;
struct Usual { double low[octaves], middle[octaves], high[octaves]; };
constexpr Usual usual[numDrums] = {
    { { -30,  -6, -11, -19, -27, -35, -41, -46, -52, -60 }, { -23,  -2,  -5, -12, -22, -30, -36, -40, -45, -52 }, { -15,  -1,  -3, -10, -19, -22, -24, -26, -28, -34 } }, // kick
    { { -40, -31, -16,  -8, -14, -20, -20, -18, -17, -27 }, { -28, -25,  -8,  -5, -11, -18, -18, -16, -14, -20 }, { -24, -22,  -3,  -2,  -7, -12, -11,  -8,  -8, -14 } }, // snare
    { { -50, -40, -36, -27, -15,  -7,  -7, -13, -17, -30 }, { -44, -33, -27, -19, -10,  -5,  -5, -10, -13, -25 }, { -38, -30, -24, -14,  -7,  -3,  -3,  -7,  -9, -16 } }, // clap
    { { -60, -48, -38, -32, -28, -27, -24, -15,  -8, -16 }, { -45, -38, -32, -25, -20, -21, -17, -10,  -4,  -9 }, { -38, -32, -25, -19, -13, -14, -11,  -5,  -2,  -5 } }, // closed hat
    { { -60, -56, -50, -45, -38, -30, -24, -14,  -5, -12 }, { -47, -42, -38, -29, -22, -20, -15,  -8,  -3,  -8 }, { -41, -34, -31, -24, -15, -14, -10,  -5,  -2,  -6 } }, // open hat
    { { -40, -27,  -8, -14, -20, -26, -32, -40, -48, -56 }, { -26, -12,  -2,  -8, -16, -23, -29, -35, -40, -46 }, { -20,  -3,  -1,  -3, -10, -16, -20, -24, -28, -34 } }, // tom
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
void fit (Buffer& x, Drum drum, double strictness, double pull, dsp::Random& random)
{
    const auto& u = usual[(size_t) drum];
    const double room = mix (1.6, 0.55, strictness);
    const auto lowest = [&] (int o) { return u.middle[o] + (u.low[o] - u.middle[o]) * room; };
    const auto highest = [&] (int o) { return std::min (0.0, u.middle[o] + (u.high[o] - u.middle[o]) * room); };

    const Spectrum spectrum (x);
    std::array<double, octaves> gain {};
    for (int pass = 0; pass < 6; ++pass)
    {
        const auto levels = spectrum.levels (gain);
        for (int o = 0; o < octaves; ++o)
        {
            const double l = levels[(size_t) o];
            const double change = l > highest (o) ? highest (o) - l : l < lowest (o) && u.middle[o] > -31.0 ? lowest (o) - l : 0.0;
            gain[(size_t) o] = juce::jlimit (-36.0, 15.0, gain[(size_t) o] + change * 0.8);
        }
    }
    for (auto& g : gain) g *= pull;
    for (int o = 0; o < octaves; ++o)
        if (std::abs (gain[(size_t) o]) > 0.2) Spectrum::band (o, gain[(size_t) o]).apply (x);

    // Highs the recording simply doesn't have (many phones stop at 8 kHz): noise that follows its waveform.
    const auto levels = spectrum.levels (gain);
    Buffer noise;
    for (int o = 5; o < octaves; ++o)
        if (const double missing = lowest (o) - levels[(size_t) o]; missing > 2.0 && u.middle[o] > -26.0)
        {
            if (noise.empty())
            {
                noise = x;
                for (auto& v : noise) v = (float) (random.bipolar() * std::abs (v));
            }
            auto band = noise;
            dsp::Filter::make (dsp::Filter::Kind::band, centre (o), 1.0, 0.0, workRate).apply (band);
            dsp::Filter::make (dsp::Filter::Kind::band, centre (o), 1.0, 0.0, workRate).apply (band);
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
    const double tune = std::pow (2.0, settings.tune / 12.0), pull = pullFor (settings);
    if (const double lowest = lowestPitch (drum); lowest > 0.0)
        return speedFor (root (cut (sound, moment)), lowest, pull) * tune;
    return speedFor (moment, airFor (drum), pull) * tune;
}

std::vector<float> DrumMaker::make (const Sound& sound, const Moment& moment, Drum drum, Shape settings)
{
    const auto p = cut (sound, moment);
    const double amount = juce::jlimit (0.0, 1.0, (double) settings.drumness);
    const double pull = pullFor (settings), strictness = ramp (amount, 0.4, 1.0);
    const double tune = std::pow (2.0, settings.tune / 12.0);
    dsp::Random random ((uint64_t) (moment.start + 1) * 31 + (uint64_t) drum);

    // A sound that rings long makes a drum that rings long, a dry tick a dry one.
    static constexpr double usualLength[numDrums] = { 0.46, 0.34, 0.26, 0.12, 0.80, 0.62, 0.17, 2.0 };
    const double own = juce::jlimit (0.03, 1.5, moment.length / workRate);
    const double longer = juce::jlimit (0.2, 4.0, (double) settings.length);
    const double seconds = usualLength[(size_t) drum] * juce::jlimit (0.45, 1.9, std::pow (own / 0.22, 0.5)) * longer;
    const double whole = seconds * 1.2 + 0.03;
    const double bright = juce::jlimit (0.0, 1.0, std::log (std::max (60.0f, moment.centroid) / 400.0) / std::log (20.0));
    const double noisy = juce::jlimit (0.0, 1.0, (double) moment.noisiness);

    Buffer made;
    const auto body = [&] (Sweep sweep, double time, double focus, double rest)
    {
        auto y = makeBody (p, lowestPitch (drum), sweep, time * 1.2 + 0.03, focus, pull, tune);
        dampen (y, rest, 0.02 * longer, pull);
        normalise (y);
        return y;
    };
    switch (drum)
    {
        case Drum::kick:
        {
            made = body ({ 1.0 + 2.2 * bright, 0.016 + 0.016 * (1.0 - bright), 3.0 + 7.0 * bright }, seconds, 0.9, 260.0 * std::pow (9.0, bright));
            shape (made, [&] (double t) { return decay (std::max (0.0, t - 0.018), seconds); });
            addTo (made, makeClick (p, 1800.0, 5000.0, 900.0, 0.018, pull), 0.08 + 0.22 * bright);
            break;
        }
        case Drum::snare:
        {
            made = body ({ 0.4 + 0.5 * bright, 0.015, 1.5 }, seconds * 0.8, 0.7, 700.0);
            shape (made, [&] (double t) { return decay (t, seconds * 0.6); });
            auto rattle = makeAir (p, airFor (drum), whole, pull, tune, random);
            dsp::highPass (rattle, 900.0 * pull + 20.0, workRate);
            shape (rattle, [&] (double t) { return 0.35 * decay (t, 0.06 * longer) + 0.65 * decay (t, seconds * 1.1); });
            addTo (made, rattle, 0.95 + 0.4 * noisy);
            addTo (made, makeClick (p, 2500.0, 6000.0, 1500.0, 0.012, pull), 0.12);
            break;
        }
        case Drum::clap:
        {
            made = makeAir (p, airFor (drum), whole + 0.03, pull, tune, random);
            // A few quick hands, never quite together, then everyone at once and the room.
            std::array<double, 4> at { 0.0, 0.0, 0.0, 0.0 };
            for (size_t i = 1; i < at.size(); ++i) at[i] = at[i - 1] + 0.0075 + 0.006 * random.uniform();
            shape (made, [&] (double t)
            {
                static constexpr double level[] = { 0.85, 0.75, 0.85, 1.0 };
                double e = 0.0;
                for (size_t i = 0; i < at.size(); ++i)
                    if (t >= at[i])
                    {
                        const double s = t - at[i], rise = std::min (1.0, s / 0.0004);
                        e = std::max (e, level[i] * rise * (i < 3 ? decay (s, 0.022) : 0.72 * decay (s, 0.08 * longer) + 0.28 * decay (s, seconds)));
                    }
                return std::pow (e, pull);
            });
            break;
        }
        case Drum::closedHat:
        case Drum::openHat:
        case Drum::crash:
        {
            const bool crash = drum == Drum::crash;
            made = makeAir (p, airFor (drum), whole, pull, tune, random);
            for (int i = 0; i < 2; ++i) dsp::highPass (made, mix (20.0, crash ? 200.0 : 500.0, pull), workRate);
            shape (made, [&] (double t)
            {
                if (drum == Drum::closedHat) return 0.35 * decay (t, 0.05 * longer) + 0.65 * decay (t, seconds);
                if (drum == Drum::openHat)   return (0.15 * decay (t, 0.04) + 0.85 * decay (t, seconds * 1.6)) * (1.0 - ramp (t, seconds * 0.4, seconds * 0.75)); // rings, then shuts
                return 0.2 * decay (t, 0.12) + 0.8 * decay (t, seconds);
            });
            break;
        }
        case Drum::tom:
        {
            made = body ({ 0.10 + 0.15 * bright, 0.05, 1.0 }, seconds, 1.0, 600.0 * std::pow (5.0, bright));
            shape (made, [&] (double t) { return decay (t, seconds); });
            addTo (made, makeClick (p, 1200.0, 4000.0, 700.0, 0.015, pull), 0.10);
            break;
        }
        case Drum::perc:
        {
            made = body ({ 0.25, 0.01, 0.8 }, seconds, 0.45, 5000.0);
            shape (made, [&] (double t) { return decay (t, seconds); });
            addTo (made, makeClick (p, 1800.0, 5000.0, 900.0, 0.012, pull), 0.22);
            break;
        }
    }
    normalise (made);
    fit (made, drum, strictness, pull, random);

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
    dsp::highPass (made, drum == Drum::kick ? 24.0 : 35.0, workRate);
    const double drive = drum == Drum::kick ? 1.4 : drum == Drum::snare || drum == Drum::tom || drum == Drum::clap ? 1.2 : 0.6;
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
