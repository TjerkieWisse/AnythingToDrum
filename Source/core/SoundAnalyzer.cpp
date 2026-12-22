#include "SoundAnalyzer.h"
#include "Dsp.h"

#include <juce_dsp/juce_dsp.h>
#include <numeric>

namespace atd
{
namespace
{
constexpr int frameSize = 1024, hop = 256;
constexpr int spectrumSize = 2048;
constexpr int block = 441; // 10 ms

const std::vector<float>& hann (int size)
{
    static const auto make = [] (int n)
    {
        std::vector<float> w ((size_t) n);
        for (int i = 0; i < n; ++i) w[(size_t) i] = (float) (0.5 - 0.5 * std::cos (2.0 * dsp::pi * i / n));
        return w;
    };
    static const auto small = make (frameSize), large = make (spectrumSize);
    return size == frameSize ? small : large;
}

// Magnitudes of one windowed frame (samples outside the sound are silence).
void frameMagnitudes (const juce::dsp::FFT& fft, const std::vector<float>& x, int start, int size,
                      std::vector<float>& buffer, std::vector<float>& mags)
{
    buffer.assign ((size_t) size * 2, 0.0f);
    const auto& w = hann (size);
    for (int i = std::max (0, -start); i < size && start + i < (int) x.size(); ++i)
        buffer[(size_t) i] = x[(size_t) (start + i)] * w[(size_t) i];
    fft.performFrequencyOnlyForwardTransform (buffer.data(), true);
    mags.assign (buffer.begin(), buffer.begin() + size / 2 + 1);
}

// Loudness per 10 ms block, in dB.
std::vector<float> blockLevels (const std::vector<float>& x)
{
    std::vector<float> levels;
    for (int s = 0; s < (int) x.size(); s += block)
        levels.push_back (dsp::toDb (dsp::rms (x.data() + s, std::min (block, (int) x.size() - s))));
    return levels;
}

// How suddenly the spectrum gains energy, per frame: peaks where something starts.
std::vector<float> onsetStrength (const std::vector<float>& x)
{
    const juce::dsp::FFT fft (10);
    const int frames = (int) x.size() / hop + 1;
    std::vector<float> strength ((size_t) frames, 0.0f), buffer, mags, previous;
    for (int f = 0; f < frames; ++f)
    {
        frameMagnitudes (fft, x, f * hop - frameSize / 2, frameSize, buffer, mags);
        for (auto& m : mags) m = std::log1p (30.0f * m);
        if (! previous.empty())
        {
            float sum = 0.0f;
            for (size_t k = 1; k < mags.size(); ++k) sum += std::max (0.0f, mags[k] - previous[k]);
            strength[(size_t) f] = sum / (float) mags.size();
        }
        else
        {
            strength[(size_t) f] = std::accumulate (mags.begin(), mags.end(), 0.0f) / (float) mags.size();
        }
        std::swap (previous, mags);
    }
    return strength;
}

// The exact sample where the sound found around `around` starts: just before its steepest rise.
int pinStart (const std::vector<float>& x, int around)
{
    constexpr int step = 32, window = 64;
    const int from = std::max (0, around - frameSize / 2), to = std::min ((int) x.size(), around + frameSize);
    std::vector<double> energy;
    for (int s = from; s + window <= to; s += step)
        energy.push_back (dsp::rms (x.data() + s, window));
    if (energy.size() < 4)
        return from;

    size_t steepest = 0;
    double best = -1.0;
    for (size_t i = 0; i + 4 < energy.size(); ++i)
    {
        const double rise = energy[i + 4] - energy[i];
        if (rise > best) { best = rise; steepest = i; }
    }
    const double top = energy[std::min (energy.size() - 1, steepest + 4)], floor = energy[steepest];
    size_t i = std::min (energy.size() - 1, steepest + 4);
    while (i > 0 && energy[i] > floor + 0.08 * (top - floor)) --i;
    return from + (int) i * step;
}

// How long the moment lasts: until it's 40 dB down, or the next one begins (`limit`).
int measureLength (const std::vector<float>& levels, int start, int limit)
{
    const int first = start / block;
    float top = -100.0f;
    int b = first;
    for (; b < (int) levels.size() && b * block < limit; ++b)
    {
        top = std::max (top, levels[(size_t) b]);
        if (b > first + 1 && levels[(size_t) b] < top - 40.0f)
            break;
    }
    return std::max (1, std::min (std::max (start + block, b * block), limit) - start);
}

void describe (const juce::dsp::FFT& fft, const std::vector<float>& audio, Moment& m)
{
    // Only the part that belongs to it, and a little of what came before: a loud hit right after a quiet
    // moment would otherwise decide what the moment seems to be. It starts a whole number of blocks in.
    const int begin = std::max (0, m.start - 8 * block), end = std::min ({ m.next, (int) audio.size(), m.start + (int) (0.5 * workRate) });
    const std::vector<float> x (audio.begin() + begin, audio.begin() + std::max (begin, end));
    const auto levels = blockLevels (x);
    const int start = m.start - begin;

    // Loudness, and how far it rises above the 40 ms before it.
    const int first = start / block;
    m.levelDb = -100.0f;
    for (int b = first; b < (int) levels.size() && b < first + 12 && b * block < start + std::max (m.length, block); ++b)
        m.levelDb = std::max (m.levelDb, levels[(size_t) b]);
    float before = -100.0f;
    for (int b = std::max (0, first - 5); b < first; ++b)
        before = std::max (before, levels[(size_t) b]);
    m.attack = juce::jlimit (0.0f, 40.0f, m.levelDb - before);

    // The average spectrum of its first 150 ms.
    std::vector<float> buffer, mags;
    std::vector<double> power ((size_t) spectrumSize / 2 + 1, 0.0);
    const int span = juce::jlimit (1, (int) (0.15 * workRate), m.length);
    for (int s = 0; s < span; s += spectrumSize / 2)
    {
        frameMagnitudes (fft, x, start + s - spectrumSize / 4, spectrumSize, buffer, mags);
        for (size_t k = 0; k < power.size(); ++k) power[k] += (double) mags[k] * mags[k];
    }
    double sum = 0.0, weighted = 0.0;
    const double binHz = workRate / spectrumSize;
    for (size_t k = 2; k < power.size(); ++k)
    {
        const double mag = std::sqrt (power[k]);
        sum += mag;
        weighted += mag * (double) k * binHz;
    }
    m.centroid = sum > 0.0 ? (float) (weighted / sum) : 1000.0f;

    // Noisiness: how flat the spectrum is within each half octave (a tone stands out in it), averaged
    // over the bands that matter for this sound. Noise comes out at about 1, a pure tone near 0.
    double flat = 0.0, weights = 0.0;
    for (double lo = 250.0; lo < 14000.0; lo *= 1.414)
    {
        const int a = (int) (lo / binHz), b = std::max (a + 12, (int) (lo * 1.414 / binHz));
        double logs = 0.0, mean = 0.0;
        for (int k = a; k < b; ++k) { logs += std::log (power[(size_t) k] + 1.0e-12); mean += power[(size_t) k]; }
        mean /= (b - a);
        const double w = std::sqrt (mean);
        flat += w * std::exp (logs / (b - a)) / (mean + 1.0e-12);
        weights += w;
    }
    m.noisiness = weights > 0.0 ? (float) juce::jlimit (0.0, 1.0, flat / weights / 0.85) : 0.0f;

    // Pitch, 50 to 1500 Hz: the lag at which the sound best repeats itself (normalised
    // autocorrelation; the shortest of the lags that are about as good, so it isn't an octave low).
    constexpr int window = 2048, minLag = (int) (workRate / 1500.0), maxLag = (int) (workRate / 50.0);
    const int from = start + std::min (m.length / 4, (int) (0.02 * workRate));
    std::vector<float> seg ((size_t) (window + maxLag), 0.0f);
    for (int i = 0; i < (int) seg.size() && from + i < (int) x.size(); ++i) seg[(size_t) i] = x[(size_t) (from + i)];
    std::vector<double> squares (seg.size() + 1, 0.0);
    for (size_t i = 0; i < seg.size(); ++i) squares[i + 1] = squares[i] + (double) seg[i] * seg[i];
    std::vector<float> corr ((size_t) maxLag + 1, 0.0f);
    for (int lag = minLag; lag <= maxLag; ++lag)
    {
        float dot = 0.0f;
        for (int i = 0; i < window; i += 2) dot += seg[(size_t) i] * seg[(size_t) (i + lag)];
        const double e = std::sqrt (squares[window] * (squares[(size_t) (lag + window)] - squares[(size_t) lag]));
        corr[(size_t) lag] = e > 1.0e-9 ? (float) (2.0 * dot / e) : 0.0f;
    }
    // Skip the peak around lag 0 (every smooth sound resembles itself a few samples later).
    int lag = minLag;
    while (lag < maxLag && corr[(size_t) lag] > 0.3f && corr[(size_t) lag + 1] <= corr[(size_t) lag]) ++lag;
    const int searchFrom = lag;
    float bestCorr = 0.0f;
    for (; lag <= maxLag; ++lag) bestCorr = std::max (bestCorr, corr[(size_t) lag]);
    m.pitch = 0.0f;
    m.tonality = juce::jlimit (0.0f, 1.0f, bestCorr);
    for (lag = std::max (searchFrom, minLag + 1); lag < maxLag; ++lag)
        if (corr[(size_t) lag] > 0.88f * bestCorr && corr[(size_t) lag] >= corr[(size_t) lag - 1] && corr[(size_t) lag] >= corr[(size_t) lag + 1])
        {
            const float a = corr[(size_t) lag - 1], b = corr[(size_t) lag], c = corr[(size_t) lag + 1];
            const float shift = std::abs (a - 2.0f * b + c) > 1.0e-6f ? 0.5f * (a - c) / (a - 2.0f * b + c) : 0.0f;
            m.pitch = (float) (workRate / (lag + shift));
            break;
        }
    if (m.pitch <= 0.0f)
        m.tonality = 0.0f;
}

// Places in the sound of about 0..1 by rank, so "bright" means bright for this sound: even a sound
// that's dull all over gets its brightest moment for the hi-hat.
std::vector<float> ranks (const std::vector<Moment>& moments, float (*feature) (const Moment&))
{
    std::vector<size_t> order (moments.size());
    std::iota (order.begin(), order.end(), 0);
    std::stable_sort (order.begin(), order.end(), [&] (size_t a, size_t b) { return feature (moments[a]) < feature (moments[b]); });
    std::vector<float> r (moments.size(), 0.5f);
    if (moments.size() > 1)
        for (size_t i = 0; i < order.size(); ++i) r[order[i]] = (float) i / (float) (order.size() - 1);
    return r;
}

void choose (Sound& sound)
{
    const auto& ms = sound.moments;
    const auto level = ranks (ms, [] (const Moment& m) { return m.levelDb; });
    const auto bright = ranks (ms, [] (const Moment& m) { return m.centroid; });
    const auto noisy = ranks (ms, [] (const Moment& m) { return m.noisiness; });
    const auto tonal = ranks (ms, [] (const Moment& m) { return m.tonality; });
    const auto attack = ranks (ms, [] (const Moment& m) { return m.attack; });
    const auto length = ranks (ms, [] (const Moment& m) { return (float) m.length; });

    auto suits = [&] (Drum d, size_t i) -> float
    {
        const float mid = 1.0f - std::abs (2.0f * bright[i] - 1.0f);
        switch (d)
        {
            case Drum::kick:      return 0.8f * attack[i] + 0.9f * level[i] + 0.7f * (1.0f - bright[i]) + 0.3f * tonal[i];
            case Drum::snare:     return 0.8f * attack[i] + 0.8f * level[i] + 0.6f * noisy[i] + 0.3f * mid;
            case Drum::clap:      return 0.5f * attack[i] + 0.5f * level[i] + 0.8f * noisy[i] + 0.4f * mid;
            case Drum::closedHat:
            case Drum::openHat:   return 1.0f * bright[i] + 0.5f * noisy[i] + 0.4f * attack[i] + 0.4f * level[i];
            case Drum::tom:       return 1.0f * tonal[i] + 0.6f * (1.0f - bright[i]) + 0.6f * level[i];
            case Drum::perc:      return 0.8f * tonal[i] + 0.8f * attack[i] + 0.3f * bright[i] + 0.6f * level[i];
            case Drum::crash:     return 0.7f * bright[i] + 0.7f * noisy[i] + 0.7f * length[i] + 0.5f * level[i];
        }
        return 0.0f;
    };

    // The best moment for each drum, spread out so the kit uses different parts of the sound. The two
    // hi-hats are one instrument, so the open one starts on the same moment as the closed one.
    std::vector<int> used (ms.size(), 0);
    constexpr Drum order[] = { Drum::kick, Drum::snare, Drum::closedHat, Drum::openHat, Drum::clap, Drum::tom, Drum::crash, Drum::perc };
    for (auto d : order)
    {
        auto& picks = sound.choices[(size_t) d];
        picks.clear();
        std::vector<std::pair<float, int>> scored;
        for (size_t i = 0; i < ms.size(); ++i)
        {
            const float taken = d == Drum::openHat ? 0.0f : 0.8f * (float) used[i];
            scored.push_back ({ suits (d, i) - taken, (int) i });
        }
        if (d == Drum::openHat)
            picks = sound.choices[(size_t) Drum::closedHat];
        else
        {
            std::stable_sort (scored.begin(), scored.end(), [] (auto& a, auto& b) { return a.first > b.first; });
            for (int i = 0; i < std::min (maxChoices, (int) scored.size()); ++i)
                picks.push_back (scored[(size_t) i].second);
            ++used[(size_t) picks.front()];
        }
    }
}
} // namespace

Sound SoundAnalyzer::analyse (std::vector<float> audio)
{
    Sound sound;
    dsp::highPass (audio, 25.0, workRate);
    if (dsp::peak (audio) < 1.0e-4f) // silence
        return sound;
    // Quiet recordings are as usable as loud ones.
    const float gain = 0.9f / dsp::peak (audio);
    for (auto& v : audio) v *= gain;
    sound.audio = std::move (audio);
    const auto& x = sound.audio;

    const auto levels = blockLevels (x);
    const float loudest = *std::max_element (levels.begin(), levels.end());
    auto levelAt = [&] (int sample)
    {
        float top = -100.0f;
        for (int b = sample / block; b < std::min ((int) levels.size(), sample / block + 5); ++b) top = std::max (top, levels[(size_t) b]);
        return top;
    };

    // Everything that starts suddenly: peaks of the onset strength that stand out from what's around.
    const auto strength = onsetStrength (x);
    const int frames = (int) strength.size();
    std::vector<std::pair<float, int>> starts; // how sudden, where
    for (int f = 0; f < frames; ++f)
    {
        bool top = strength[(size_t) f] > 0.0f;
        for (int g = std::max (0, f - 5); top && g <= std::min (frames - 1, f + 5); ++g)
            top = strength[(size_t) g] < strength[(size_t) f] || (g >= f && strength[(size_t) g] <= strength[(size_t) f]);
        if (! top)
            continue;
        const int a = std::max (0, f - 40), b = std::min (frames, f + 40);
        const float mean = std::accumulate (strength.begin() + a, strength.begin() + b, 0.0f) / (float) (b - a);
        if (strength[(size_t) f] > 1.7f * mean + 0.08f && levelAt (f * hop) > loudest - 40.0f)
            starts.push_back ({ strength[(size_t) f] - mean, pinStart (x, f * hop) });
    }
    // At most 160 of them: the most sudden ones.
    std::stable_sort (starts.begin(), starts.end(), [] (auto& a, auto& b) { return a.first > b.first; });
    std::vector<int> places;
    auto add = [&] (int place, double minGapSeconds)
    {
        for (int p : places)
            if (std::abs (p - place) < (int) (minGapSeconds * workRate)) return;
        places.push_back (place);
    };
    for (auto& s : starts)
        if (places.size() < 160) add (s.second, 0.05);
    auto clear = places; // the places where something really starts
    std::sort (clear.begin(), clear.end());

    // A sound with few or no clear starts (one bark, a hum, wind): also its loudest places, spread over
    // the part of it that can be heard.
    if (places.size() < 16)
    {
        std::vector<std::pair<float, int>> loud;
        for (int b = 0; b < (int) levels.size(); b += 2)
            if (levels[(size_t) b] > loudest - 30.0f) loud.push_back ({ levels[(size_t) b], b * block });
        std::stable_sort (loud.begin(), loud.end(), [] (auto& a, auto& b) { return a.first > b.first; });
        const double gap = juce::jlimit (0.03, 2.0, (double) loud.size() * 2 * block / workRate / 30.0);
        for (auto& l : loud)
            if (places.size() < 24) add (l.second, gap);
    }
    std::sort (places.begin(), places.end());

    const juce::dsp::FFT fft (11);
    for (int place : places)
    {
        Moment m;
        m.start = place;
        const auto following = std::upper_bound (clear.begin(), clear.end(), place);
        m.next = following != clear.end() ? *following : (int) x.size();
        m.length = measureLength (levels, m.start, std::min (m.next, m.start + (int) (2.0 * workRate)));
        describe (fft, x, m);
        sound.moments.push_back (m);
    }
    choose (sound);
    return sound;
}

Moment SoundAnalyzer::momentAt (const Sound& sound, int sample, int length, int snap)
{
    const auto& x = sound.audio;
    sample = juce::jlimit (0, std::max (0, (int) x.size() - block), sample);
    const Moment* nearest = nullptr;
    int next = (int) x.size();
    const int nothing = std::max (snap, (int) (0.02 * workRate)); // the next hit can't be this one
    auto begins = [&] (int place) { if (place > sample + nothing) next = std::min (next, place); };
    if (! sound.moments.empty()) begins (sound.moments.front().start);
    for (auto& m : sound.moments)
    {
        if (std::abs (m.start - sample) <= snap && (nearest == nullptr || std::abs (m.start - sample) < std::abs (nearest->start - sample)))
            nearest = &m;
        begins (m.next);
    }
    if (nearest != nullptr && length <= 0)
        return *nearest;

    Moment m;
    m.start = nearest != nullptr ? nearest->start : sample;
    if (length > 0)
    {
        m.next = std::min ((int) x.size(), m.start + length);
        m.length = std::max (1, m.next - m.start);
    }
    else
    {
        // (Only looks at the two seconds it can last: this has to be quick while dragging.)
        const int base = m.start / block * block, limit = std::min (next, m.start + (int) (2.0 * workRate));
        m.next = next;
        m.length = measureLength (blockLevels ({ x.begin() + base, x.begin() + std::min ((int) x.size(), limit + block) }), m.start - base, limit - base);
    }
    describe (juce::dsp::FFT (11), x, m);
    return m;
}
} // namespace atd
