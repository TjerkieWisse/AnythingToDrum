#include "DrumMaker.h"
#include "Dsp.h"

#include <juce_dsp/juce_dsp.h>
#include <complex>
#include <functional>

namespace atd
{
namespace
{
using Buffer = std::vector<float>;
int samples (double seconds) { return (int) std::lround (seconds * workRate); }

// 1 at t = 0, 60 dB down at t = t60.
double decay (double t, double t60) { return std::exp (-6.9078 * t / t60); }

//==============================================================================
// Texture

// Makes a piece of the sound last as long as needed, with an even loudness: overlapping grains, first
// reading straight through the moment, then from random places in its loud part. The first grain starts
// at full level, so the attack stays the sound's own.
Buffer sustain (const Buffer& piece, int length, dsp::Random& random)
{
    constexpr int grain = 1764, step = grain / 2; // 40 ms
    const int n = (int) piece.size();
    Buffer out ((size_t) (length + grain), 0.0f);

    // Its loud part: from the start to the last place within 24 dB of its loudest.
    constexpr int block = 220;
    double loudest = 0.0;
    for (int s = 0; s + block <= n; s += block) loudest = std::max (loudest, dsp::rms (piece.data() + s, block));
    int loudEnd = std::min (n, block);
    for (int s = 0; s + block <= n; s += block)
        if (dsp::rms (piece.data() + s, block) > loudest * 0.063) loudEnd = s + block;

    for (int at = 0, index = 0; at < length; at += step, ++index)
    {
        int read = at;
        if (at + step > loudEnd)
        {
            // A piece shorter than a grain (a click) lands at a random place inside the grain instead.
            const int room = loudEnd - grain;
            read = room > 0 ? (int) (random.uniform() * room) : -(int) (random.uniform() * (grain - loudEnd) * 0.8);
            if (index == 0) read = 0;
        }
        double energy = 0.0;
        for (int i = 0; i < grain; ++i)
            if (const int p = read + i; p >= 0 && p < n) energy += (double) piece[(size_t) p] * piece[(size_t) p];
        const double level = std::sqrt (energy / grain);
        const float gain = (float) (1.0 / std::max (level, loudest * 0.02 + 1.0e-6)) * (index > 0 && random.uniform() < 0.5 && at >= loudEnd ? -1.0f : 1.0f);
        for (int i = 0; i < grain; ++i)
        {
            const int p = read + i;
            if (p < 0 || p >= n) continue;
            const double w = index == 0 && i < step ? 1.0 : 0.5 - 0.5 * std::cos (2.0 * dsp::pi * i / grain);
            out[(size_t) (at + i)] += piece[(size_t) p] * gain * (float) w;
        }
    }
    out.resize ((size_t) length);
    return out;
}

// Level a drum should have at a frequency (dB), some time after the hit.
using Tone = std::function<double (double freq, double time)>;

// Straight lines between points (frequency on a log scale).
double curve (double freq, std::initializer_list<std::pair<double, double>> points)
{
    auto previous = *points.begin();
    if (freq <= previous.first) return previous.second;
    for (auto& p : points)
    {
        if (freq <= p.first && p.first > previous.first)
            return previous.second + (p.second - previous.second) * std::log (freq / previous.first) / std::log (p.first / previous.first);
        previous = p;
    }
    return previous.second;
}

// The frequency bands the texture is shaped in, and the transform behind them.
struct Bands
{
    static constexpr int order = 10, size = 1 << order, step = size / 4, bins = size / 2 + 1, count = 30;
    std::array<float, size> window {};
    std::array<double, bins> position {}; // which band a frequency falls in (between two: part of each)
    std::array<double, count> centre {};  // Hz

    // Evenly spread over the ear's own scale, from the first frequency the transform can tell from 0 Hz.
    Bands()
    {
        const double lowest = ear (workRate / size), range = ear (workRate / 2.0) - lowest;
        for (int i = 0; i < size; ++i) window[(size_t) i] = (float) std::sqrt (0.5 - 0.5 * std::cos (2.0 * dsp::pi * i / size));
        for (int k = 1; k < bins; ++k) position[(size_t) k] = (ear (k * workRate / size) - lowest) / range * (count - 1);
        for (int b = 0; b < count; ++b) centre[(size_t) b] = (std::pow (10.0, (lowest + range * b / (count - 1)) / 21.4) - 1.0) / 0.00437;
    }
    static double ear (double freq) { return 21.4 * std::log10 (1.0 + 0.00437 * freq); }
};

// Pulls the sound's loudness in every frequency band, moment by moment, towards `tone`; what happens
// inside a band (its harmonics, crackle, wobble) stays the sound's own. `amount` 0 leaves it as it is.
// Where the sound has next to nothing in a band to turn up (a phone recording often stops at 8 kHz),
// the band is filled with noise that follows the sound's own waveform.
Buffer shapeTone (const Buffer& in, const Tone& tone, double amount, dsp::Random& random)
{
    static const Bands table;
    constexpr int size = Bands::size, step = Bands::step, bins = Bands::bins, bands = Bands::count;
    constexpr double maxBoostDb = 36.0;
    const juce::dsp::FFT fft (Bands::order);
    const auto& window = table.window;
    const auto& position = table.position;
    const auto& centre = table.centre;

    const int n = (int) in.size(), frames = n / step + 4;
    Buffer noise (in.size());
    for (size_t i = 0; i < in.size(); ++i) noise[i] = (float) (random.bipolar() * (std::abs (in[i]) * 1.6 + 0.02));

    // Band energies of the sound and of the noise.
    std::vector<std::array<double, bands>> energyIn ((size_t) frames), energyNoise ((size_t) frames);
    std::vector<Buffer> spectraIn ((size_t) frames), spectraNoise ((size_t) frames);
    std::array<double, bands> binsPerBand {};
    for (int k = 1; k < bins; ++k)
    {
        const int b = std::min (bands - 2, (int) position[(size_t) k]);
        const double part = position[(size_t) k] - b;
        binsPerBand[(size_t) b] += 1.0 - part;
        binsPerBand[(size_t) b + 1] += part;
    }
    auto transform = [&] (const Buffer& x, int frame, Buffer& spectrum, std::array<double, bands>& energy)
    {
        spectrum.assign ((size_t) size * 2, 0.0f);
        const int start = (frame - 3) * step;
        for (int i = 0; i < size; ++i)
            if (const int p = start + i; p >= 0 && p < n) spectrum[(size_t) i] = x[(size_t) p] * window[(size_t) i];
        fft.performRealOnlyForwardTransform (spectrum.data(), true);
        energy.fill (0.0);
        for (int k = 1; k < bins; ++k)
        {
            const double e = (double) spectrum[(size_t) k * 2] * spectrum[(size_t) k * 2] + (double) spectrum[(size_t) k * 2 + 1] * spectrum[(size_t) k * 2 + 1];
            const int b = std::min (bands - 2, (int) position[(size_t) k]);
            const double part = position[(size_t) k] - b;
            energy[(size_t) b] += e * (1.0 - part);
            energy[(size_t) b + 1] += e * part;
        }
        for (int b = 0; b < bands; ++b)
            energy[(size_t) b] = binsPerBand[(size_t) b] > 0.05 ? energy[(size_t) b] / binsPerBand[(size_t) b] : energy[(size_t) std::max (0, b - 1)];
    };
    double loudest = 1.0e-12;
    for (int f = 0; f < frames; ++f)
    {
        transform (in, f, spectraIn[(size_t) f], energyIn[(size_t) f]);
        transform (noise, f, spectraNoise[(size_t) f], energyNoise[(size_t) f]);
        for (double e : energyIn[(size_t) f]) loudest = std::max (loudest, e);
    }

    Buffer out (in.size(), 0.0f);
    std::array<double, bands> gainIn {}, gainNoise {};
    for (int f = 0; f < frames; ++f)
    {
        const double time = std::max (0.0, ((f - 3) * step + size / 2) / workRate);
        for (int b = 0; b < bands; ++b)
        {
            // Measured over three frames, so a quick flutter inside the sound isn't ironed out.
            double e = 0.0, w = 0.0;
            for (int g = std::max (0, f - 1); g <= std::min (frames - 1, f + 1); ++g) { e += energyIn[(size_t) g][(size_t) b]; w += 1.0; }
            e /= w;
            const double wanted = loudest * std::pow (10.0, tone (centre[(size_t) b], time) / 10.0);
            const double boostDb = juce::jlimit (-90.0, maxBoostDb, 10.0 * std::log10 (wanted / (e + loudest * 1.0e-12)));
            gainIn[(size_t) b] = std::pow (10.0, boostDb * amount / 20.0);
            const double missing = wanted - e * std::pow (10.0, boostDb / 10.0);
            gainNoise[(size_t) b] = missing > 0.0 ? amount * std::sqrt (missing / (energyNoise[(size_t) f][(size_t) b] + loudest * 1.0e-12)) : 0.0;
            gainNoise[(size_t) b] = std::min (gainNoise[(size_t) b], 1000.0);
        }
        auto& a = spectraIn[(size_t) f];
        const auto& c = spectraNoise[(size_t) f];
        a[0] = a[1] = 0.0f; // nothing at 0 Hz
        for (int k = 1; k < bins; ++k)
        {
            const int b = std::min (bands - 2, (int) position[(size_t) k]);
            const double part = position[(size_t) k] - b;
            const auto g1 = (float) (gainIn[(size_t) b] * (1.0 - part) + gainIn[(size_t) b + 1] * part);
            const auto g2 = (float) (gainNoise[(size_t) b] * (1.0 - part) + gainNoise[(size_t) b + 1] * part);
            for (size_t i = (size_t) k * 2; i < (size_t) k * 2 + 2; ++i) a[i] = a[i] * g1 + c[i] * g2;
        }
        fft.performRealOnlyInverseTransform (a.data());
        const int start = (f - 3) * step;
        for (int i = 0; i < size; ++i)
            if (const int p = start + i; p >= 0 && p < n) out[(size_t) p] += a[(size_t) i] * window[(size_t) i] * 0.5f;
    }
    return out;
}

//==============================================================================
// Body

constexpr int maxHarmonics = 24;

// The sound's waveform as harmonics of its pitch, at a few places through the moment, so the body's
// tone moves the way the sound's does.
struct Waveform
{
    static constexpr int places = 5;
    std::array<std::array<double, maxHarmonics>, places> level {};
    std::array<double, maxHarmonics> phase {};
    double seconds = 0.1; // time between the first and the last place
};

Waveform readWaveform (const Buffer& x, const Moment& m)
{
    Waveform w;
    const double pitch = m.tonality > 0.45f && m.pitch > 40.0f ? m.pitch : 110.0;
    const int window = std::max (samples (0.012), (int) (3.0 * workRate / pitch));
    const int span = juce::jlimit (samples (0.01), samples (0.3), m.length - window);
    w.seconds = span / workRate;
    for (int p = 0; p < Waveform::places; ++p)
    {
        const int start = m.start + p * span / (Waveform::places - 1);
        std::array<std::complex<double>, maxHarmonics> h {};
        double top = 1.0e-9;
        for (int k = 0; k < maxHarmonics; ++k)
        {
            const double w1 = 2.0 * dsp::pi * pitch * (k + 1) / workRate;
            if (w1 > dsp::pi * 0.95) break;
            const auto turn = std::polar (1.0, -w1);
            std::complex<double> osc (1.0, 0.0);
            for (int i = 0; i < window; ++i, osc *= turn)
                if (const int at = start + i; at < (int) x.size())
                    h[(size_t) k] += osc * (double) x[(size_t) at] * (0.5 - 0.5 * std::cos (2.0 * dsp::pi * i / window));
            top = std::max (top, std::abs (h[(size_t) k]));
        }
        for (int k = 0; k < maxHarmonics; ++k) w.level[(size_t) p][(size_t) k] = std::abs (h[(size_t) k]) / top;
        if (p == 0) // relative to the first harmonic, which starts at a zero crossing
            for (int k = 0; k < maxHarmonics; ++k) w.phase[(size_t) k] = std::arg (h[(size_t) k]) - (k + 1) * std::arg (h[0]);
    }
    return w;
}

struct Body
{
    double freq;                       // where the pitch settles
    double sweep, sweepTime;           // starts this many times higher, and gets there in about this time
    double snap = 0.0;                 // an extra, very fast drop at the very start (the beater)
    double decayTime;                  // seconds to 60 dB down
    double hold = 0.0;                 // seconds before it starts to decay
    double firstOvertoneDb, slopeDb;   // the loudest the overtones can be: the second, and per octave above
};

// `amount` near 1 keeps the overtones under a drum's; lower lets through more of the sound's own.
Buffer makeBody (const Waveform& w, const Body& b, int length, double amount)
{
    Buffer out ((size_t) length, 0.0f);
    std::array<double, maxHarmonics> limit {};
    for (int k = 0; k < maxHarmonics; ++k)
        limit[(size_t) k] = k == 0 ? 1.0 : dsp::toGain ((b.firstOvertoneDb - b.slopeDb * std::log2 ((k + 1) / 2.0)) * (0.45 + 0.55 * amount));
    double phase = 0.0;
    for (int i = 0; i < length; ++i)
    {
        const double t = i / workRate;
        const double freq = b.freq * (1.0 + b.sweep * std::exp (-t / b.sweepTime) + b.snap * std::exp (-t / 0.0025));
        const double place = std::min ((double) Waveform::places - 1.001, t / w.seconds * (Waveform::places - 1));
        const int p = (int) place;
        const double mix = place - p;
        double v = std::sin (2.0 * dsp::pi * phase);
        for (int k = 1; k < maxHarmonics && freq * (k + 1) < 16000.0; ++k)
        {
            const double level = (1.0 - mix) * w.level[(size_t) p][(size_t) k] + mix * w.level[(size_t) p + 1][(size_t) k];
            if (level * limit[(size_t) k] > 1.0e-4)
                v += level * limit[(size_t) k] * std::exp (-t * k * 6.0) * std::sin (2.0 * dsp::pi * phase * (k + 1) + w.phase[(size_t) k]);
        }
        phase += freq / workRate;
        const double fade = std::min (1.0, t / 0.0006);
        out[(size_t) i] = (float) (v * fade * decay (std::max (0.0, t - b.hold), b.decayTime));
    }
    return out;
}

// The sound's own pitch, moved by whole octaves into the range where the drum lives, so a kit made
// from something musical is in its key. Something without a pitch gets the drum's usual one.
double tuned (const Moment& m, double lowest, double usual)
{
    if (m.tonality < 0.6f || m.pitch < 30.0f)
        return usual;
    double f = m.pitch;
    while (f >= lowest * 2.0) f /= 2.0;
    while (f < lowest) f *= 2.0;
    return f;
}

//==============================================================================
void addTo (Buffer& out, const Buffer& in, double gain)
{
    for (size_t i = 0; i < std::min (out.size(), in.size()); ++i) out[i] += in[i] * (float) gain;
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
Buffer enveloped (Buffer x, Envelope&& envelope)
{
    for (size_t i = 0; i < x.size(); ++i) x[i] *= (float) envelope (i / workRate);
    return x;
}
} // namespace

std::vector<float> DrumMaker::make (const Sound& sound, const Moment& moment, Drum drum, Shape shape)
{
    // Only the part of the sound that belongs to this moment, so nothing below can reach the next hit.
    const int size = (int) sound.audio.size(), begin = juce::jlimit (0, size, moment.start - 256);
    const int stop = juce::jlimit (begin, size, std::min (moment.next, moment.start + samples (3.0)));
    const Buffer x (sound.audio.begin() + begin, sound.audio.begin() + stop);
    Moment m = moment;
    m.start = moment.start - begin;
    const double amount = juce::jlimit (0.0, 1.0, (double) shape.drumness);
    const double tune = std::pow (2.0, shape.tune / 12.0);
    const double longer = juce::jlimit (0.2, 4.0, (double) shape.length);
    dsp::Random random ((uint64_t) (moment.start + 1) * 31 + (uint64_t) drum);

    static constexpr double usualLength[numDrums] = { 0.50, 0.30, 0.28, 0.13, 0.62, 0.45, 0.20, 2.2 };
    const double seconds = usualLength[(size_t) drum] * longer;
    const int length = samples (seconds * 1.25 + 0.03);
    Buffer drumSound ((size_t) length, 0.0f);

    // The sound around the moment, sped up or slowed down so its brightness sits where the drum's does
    // (by at most `most` octaves), then sustained and shaped. Loudest 5 ms at 1, no envelope yet.
    auto texture = [&] (double brightness, double most, double duration, const Tone& tone, double shaping)
    {
        const double octaves = juce::jlimit (-most, most, std::log2 (brightness / std::max (60.0f, m.centroid)));
        const double ratio = std::pow (2.0, octaves) * tune;
        const int wanted = samples (duration * 1.25 + 0.03);
        const int available = std::max (samples (0.02), std::min (m.length, samples (1.5)));
        auto piece = dsp::readResampled (x, m.start, ratio, std::min (wanted, (int) (available / ratio) + 1));
        auto t = shapeTone (sustain (piece, wanted, random), tone, shaping, random);
        normalise (t);
        return t;
    };
    const double shaping = 0.55 + 0.45 * amount; // how strictly the texture follows the drum's tone

    // A few milliseconds of bright texture: the stick or the beater.
    auto click = [&] (double lowest, double time)
    {
        auto t = texture (5000.0, 1.5, 0.03, [lowest] (double f, double) { return curve (f, { { lowest * 0.4, -50 }, { lowest, -4 }, { lowest * 1.6, 0 }, { 6000, -9 }, { 10000, -18 }, { 18000, -34 } }); }, 0.9);
        return enveloped (std::move (t), [time] (double s) { return decay (s, time); });
    };

    switch (drum)
    {
        case Drum::kick:
        {
            const double f = tuned (m, 38.0, 50.0) * tune;
            addTo (drumSound, makeBody (readWaveform (x, m), { f, 2.6, 0.022, 9.0, seconds, 0.02, -13.0, 9.0 }, length, amount), 1.0);
            addTo (drumSound, click (1500.0, 0.020), 0.22);
            auto skin = texture (500.0, 2.0, 0.12, [] (double fr, double t) { return curve (fr, { { 60, -14 }, { 140, 0 }, { 400, -5 }, { 1500, -18 }, { 6000, -40 } }) - 60.0 * t; }, shaping);
            addTo (drumSound, enveloped (std::move (skin), [&] (double t) { return decay (t, 0.13 * longer); }), 0.20);
            break;
        }
        case Drum::snare:
        {
            const double f = tuned (m, 135.0, 185.0) * tune;
            const auto wave = readWaveform (x, m);
            addTo (drumSound, makeBody (wave, { f, 0.7, 0.012, 1.5, seconds * 0.70, 0.0, -8.0, 7.0 }, length, amount), 0.80);
            addTo (drumSound, makeBody (wave, { f * 1.78, 0.5, 0.010, 0.0, seconds * 0.40, 0.0, -12.0, 9.0 }, length, amount), 0.30);
            auto wires = texture (4200.0, 1.7, seconds, [] (double fr, double t) { return curve (fr, { { 150, -30 }, { 400, -9 }, { 900, -3 }, { 2500, 0 }, { 6000, -2 }, { 11000, -6 }, { 18000, -18 } }) - 20.0 * t * std::log2 (std::max (1.0, fr / 2000.0)); }, shaping);
            addTo (drumSound, enveloped (std::move (wires), [&] (double t) { return 0.5 * decay (t, 0.06 * longer) + 0.5 * decay (t, seconds); }), 0.62);
            addTo (drumSound, click (2200.0, 0.014), 0.40);
            break;
        }
        case Drum::clap:
        {
            auto hands = texture (2200.0, 1.7, seconds + 0.03, [] (double fr, double t) { return curve (fr, { { 250, -34 }, { 550, -13 }, { 900, -1 }, { 1300, 0 }, { 2000, -5 }, { 4500, -13 }, { 9000, -21 }, { 16000, -34 } }) - 12.0 * t * std::log2 (std::max (1.0, fr / 2000.0)); }, shaping);
            // Three quick hands, then everyone at once and the room.
            addTo (drumSound, enveloped (std::move (hands), [&] (double t)
            {
                static constexpr double at[] = { 0.0, 0.0105, 0.0215, 0.032 };
                static constexpr double level[] = { 0.85, 0.75, 0.85, 1.0 };
                double e = 0.0;
                for (int i = 0; i < 4; ++i)
                    if (t >= at[i])
                    {
                        const double s = t - at[i], rise = std::min (1.0, s / 0.0004);
                        e = std::max (e, level[i] * rise * (i < 3 ? decay (s, 0.022) : 0.72 * decay (s, 0.08 * longer) + 0.28 * decay (s, seconds)));
                    }
                return e;
            }), 1.0);
            break;
        }
        case Drum::closedHat:
        case Drum::openHat:
        case Drum::crash:
        {
            const bool crash = drum == Drum::crash;
            auto metal = texture (crash ? 6500.0 : 8500.0, 2.2, seconds, [crash] (double fr, double t)
            {
                return crash ? curve (fr, { { 200, -46 }, { 700, -22 }, { 2000, -9 }, { 4500, -1 }, { 8000, 0 }, { 12000, -4 }, { 18000, -18 } }) - 7.0 * t * std::log2 (std::max (1.0, fr / 3000.0))
                             : curve (fr, { { 200, -44 }, { 800, -25 }, { 2500, -15 }, { 5000, -6 }, { 8000, -1 }, { 10500, 0 }, { 14000, -5 }, { 19000, -20 } });
            }, shaping);
            dsp::highPass (metal, crash ? 200.0 : 450.0, workRate); // a single loud tone leaks past the bands
            addTo (drumSound, enveloped (std::move (metal), [&] (double t)
            {
                if (drum == Drum::closedHat) return 0.35 * decay (t, 0.06 * longer) + 0.65 * decay (t, seconds);
                if (drum == Drum::openHat)   return 0.12 * decay (t, 0.04) + 0.88 * decay (t, seconds);
                return 0.2 * decay (t, 0.12) + 0.8 * decay (t, seconds);
            }), 1.0);
            break;
        }
        case Drum::tom:
        {
            const double f = tuned (m, 78.0, 105.0) * tune;
            addTo (drumSound, makeBody (readWaveform (x, m), { f, 0.75, 0.035, 2.0, seconds, 0.0, -10.0, 8.0 }, length, amount), 1.0);
            auto skin = texture (900.0, 2.0, 0.15, [] (double fr, double t) { return curve (fr, { { 80, -16 }, { 200, 0 }, { 700, -6 }, { 2500, -14 }, { 8000, -34 } }) - 50.0 * t; }, shaping);
            addTo (drumSound, enveloped (std::move (skin), [&] (double t) { return decay (t, 0.12 * longer); }), 0.30);
            addTo (drumSound, click (1200.0, 0.018), 0.15);
            break;
        }
        case Drum::perc:
        {
            const double f = tuned (m, 300.0, 420.0) * tune;
            addTo (drumSound, makeBody (readWaveform (x, m), { f, 0.25, 0.010, 0.8, seconds, 0.0, -3.0, 5.0 }, length, amount), 0.85);
            auto knock = texture (1800.0, 1.5, seconds, [] (double fr, double t) { return curve (fr, { { 150, -24 }, { 500, -3 }, { 1500, 0 }, { 4000, -6 }, { 10000, -18 } }) - 40.0 * t; }, shaping * 0.8);
            addTo (drumSound, enveloped (std::move (knock), [&] (double t) { return decay (t, seconds * 0.6); }), 0.50);
            addTo (drumSound, click (1800.0, 0.012), 0.25);
            break;
        }
    }

    // The sound as it was: from the moment on, until the next one begins (a drum with another hit in its
    // tail is no use), at most three times as long as the drum, and shorter the more of a drum it becomes.
    const double turn = 0.5 * dsp::pi * std::pow (amount, 0.7);
    const double wet = std::sin (turn), dry = std::cos (turn) * std::cos (turn);
    Buffer result;
    if (dry > 0.001)
    {
        const double natural = juce::jlimit (0.08, 3.0, std::max (3.0 * seconds, 0.35 * longer));
        const double alone = std::max (0.12, m.length / workRate / tune);
        const double lasting = std::min (alone, natural * std::pow (seconds / natural, std::sqrt (amount)));
        const double whole = std::max (0.002, std::min (lasting * 1.1, (stop - moment.start) / workRate / tune)); // with its fade
        auto original = dsp::readResampled (x, m.start, tune, samples (whole));
        for (size_t i = 0; i < original.size(); ++i)
        {
            const double t = i / workRate, left = 1.0 - t / whole;
            original[i] *= (float) (std::pow (decay (t, lasting * 1.4), amount) * std::min (1.0, left * 5.0));
        }
        if (drum == Drum::closedHat || drum == Drum::openHat || drum == Drum::crash) // hats don't rumble
            dsp::highPass (original, 60.0 * std::pow (100.0, amount), workRate);
        if (const float p = dsp::peak (original); p > 1.0e-6f)
            for (auto& v : original) v *= (float) (dry / p);
        result = std::move (original);
    }
    if (result.size() < drumSound.size()) result.resize (drumSound.size(), 0.0f);
    if (const float p = dsp::peak (drumSound); p > 1.0e-6f) addTo (result, drumSound, wet / p);

    // Glue: a little saturation, more for the drums that are meant to punch.
    dsp::highPass (result, drum == Drum::kick ? 22.0 : 35.0, workRate);
    const double drive = drum == Drum::kick ? 1.6 : drum == Drum::snare || drum == Drum::tom || drum == Drum::clap ? 1.3 : 0.6;
    const float top = std::max (1.0e-6f, dsp::peak (result));
    const double push = drive * amount + 0.05;
    for (auto& v : result) v = (float) (std::tanh (v / top * push) / std::tanh (push));

    // Ends where it's 60 dB down, with a short fade so it never clicks.
    int end = (int) result.size();
    while (end > samples (0.02) && std::abs (result[(size_t) end - 1]) < 0.001f) --end;
    result.resize ((size_t) end);
    const int fade = std::min (end, samples (0.004));
    for (int i = 0; i < fade; ++i) result[(size_t) (end - 1 - i)] *= (float) i / (float) fade;
    const float level = dsp::toGain (info (drum).peakDb) / std::max (1.0e-6f, dsp::peak (result));
    for (auto& v : result) v *= level;
    return result;
}
} // namespace atd
