// Checks the engine on sounds made here (so what should come out is known) and on small phone clips.
// Usage: AtdEngineTest [folder with the phone clips]

#include "core/DrumMaker.h"
#include "core/Dsp.h"
#include "core/SoundAnalyzer.h"
#include "engine/PadSampler.h"
#include "media/MediaReader.h"

#include <juce_dsp/juce_dsp.h>
#include <iostream>

using namespace atd;

namespace
{
int failures = 0;
void check (bool ok, const juce::String& what)
{
    if (! ok) { ++failures; std::cout << "FAILED: " << what << "\n"; }
}

int at (double seconds) { return (int) (seconds * workRate); }

// Adds a sound that starts suddenly and dies away: a tone, or noise when freq is 0.
void addHit (std::vector<float>& x, double start, double freq, double level, double t60, double noiseAbove = 0.0)
{
    dsp::Random random ((uint64_t) (start * 1000.0) + 7);
    std::vector<float> hit ((size_t) at (t60 * 1.2));
    for (size_t i = 0; i < hit.size(); ++i)
    {
        const double t = (double) i / workRate, e = level * std::exp (-6.9 * t / t60);
        hit[i] = (float) (e * (freq > 0.0 ? std::sin (2.0 * dsp::pi * freq * t) : random.bipolar()));
    }
    if (noiseAbove > 0.0) { dsp::highPass (hit, noiseAbove, workRate); dsp::highPass (hit, noiseAbove, workRate); }
    for (size_t i = 0; i < hit.size() && (size_t) at (start) + i < x.size(); ++i) x[(size_t) at (start) + i] += hit[i];
}

// Share of a sound's energy between two frequencies, in dB.
double share (const std::vector<float>& x, double lo, double hi)
{
    constexpr int order = 14, size = 1 << order;
    std::vector<float> b ((size_t) size * 2, 0.0f);
    for (size_t i = 0; i < std::min<size_t> (x.size(), size); ++i) b[i] = x[i];
    juce::dsp::FFT (order).performFrequencyOnlyForwardTransform (b.data(), true);
    double in = 0.0, all = 1.0e-20;
    for (int k = 1; k <= size / 2; ++k)
    {
        const double f = k * workRate / size, e = (double) b[(size_t) k] * b[(size_t) k];
        all += e;
        if (f >= lo && f < hi) in += e;
    }
    return 10.0 * std::log10 (in / all + 1.0e-12);
}

// The strongest frequency in a range.
double strongest (const std::vector<float>& x, int from, double lo, double hi)
{
    double best = 0.0, bestFreq = 0.0;
    const int n = std::min ((int) x.size() - from, at (0.15));
    for (double f = lo; f < hi; f *= 1.005)
    {
        double re = 0.0, im = 0.0;
        for (int i = 0; i < n; ++i)
        {
            const double w = 0.5 - 0.5 * std::cos (2.0 * dsp::pi * i / n), v = x[(size_t) (from + i)] * w;
            re += v * std::cos (2.0 * dsp::pi * f * i / workRate);
            im += v * std::sin (2.0 * dsp::pi * f * i / workRate);
        }
        if (re * re + im * im > best) { best = re * re + im * im; bestFreq = f; }
    }
    return bestFreq;
}

std::vector<float> noise (double seconds, double level)
{
    dsp::Random random (42);
    std::vector<float> x ((size_t) at (seconds));
    for (auto& v : x) v = (float) (random.bipolar() * level);
    return x;
}

//==============================================================================
void testFindingMoments()
{
    // A thud, a burst of noise and a bright tick, over a little hiss: all three are found where they
    // start, the thud becomes the kick and the tick the hi-hat.
    auto x = noise (3.0, 0.002);
    addHit (x, 0.50, 90.0, 0.8, 0.25);
    addHit (x, 1.20, 0.0, 0.5, 0.20);
    addHit (x, 2.00, 0.0, 0.4, 0.06, 7000.0);
    const auto sound = SoundAnalyzer::analyse (x);
    check (sound.usable(), "finds something");
    for (double t : { 0.5, 1.2, 2.0 })
    {
        double nearest = 1.0;
        for (auto& m : sound.moments) nearest = std::min (nearest, std::abs (m.start / workRate - t));
        check (nearest < 0.006, "the hit at " + juce::String (t) + " s is found where it starts (off by " + juce::String (nearest * 1000.0, 1) + " ms)");
    }
    const auto best = [&] (Drum d) { return sound.moments[(size_t) sound.choices[(size_t) d].front()].start / workRate; };
    check (std::abs (best (Drum::kick) - 0.5) < 0.01, "the thud becomes the kick, not " + juce::String (best (Drum::kick), 2) + " s");
    check (std::abs (best (Drum::closedHat) - 2.0) < 0.01, "the tick becomes the hat, not " + juce::String (best (Drum::closedHat), 2) + " s");
    check (sound.choices[(size_t) Drum::openHat] == sound.choices[(size_t) Drum::closedHat], "the hats are a pair");

    // Pointing near a hit lands on it; pointing elsewhere stays put.
    check (std::abs (SoundAnalyzer::momentAt (sound, at (1.21)).start - at (1.2)) < at (0.006), "pointing near a hit lands on it");
    check (SoundAnalyzer::momentAt (sound, at (1.7)).start == at (1.7), "pointing between hits stays there");

    // Choosing exactly how much of the sound: that much, and nothing after it.
    const auto part = SoundAnalyzer::momentAt (sound, at (0.52), at (0.05), 0);
    check (part.start == at (0.52) && part.length == at (0.05) && part.next == part.start + part.length, "a chosen part is exactly that part");
    auto rest = sound;
    std::fill (rest.audio.begin() + part.next, rest.audio.end(), 0.0f);
    check (DrumMaker::make (sound, part, Drum::kick, {}) == DrumMaker::make (rest, part, Drum::kick, {}), "and the drum is made from nothing else");
    for (double ms : { 0.03, 1.0, 5.0 }) // zoomed in as far as possible
        check (DrumMaker::make (sound, SoundAnalyzer::momentAt (sound, at (0.52), std::max (1, at (ms / 1000.0)), 0), Drum::kick, {}).size() > 200, "a kick from " + juce::String (ms) + " ms");
}

void testDrumsFromAnything()
{
    std::vector<std::pair<juce::String, std::vector<float>>> sounds;
    sounds.push_back ({ "noise", noise (2.0, 0.3) });
    sounds.push_back ({ "whisper-quiet noise", noise (1.0, 0.0005) });
    std::vector<float> tone ((size_t) at (2.0)), hum = tone, inverted = tone, click ((size_t) at (0.5), 0.0f);
    for (size_t i = 0; i < tone.size(); ++i)
    {
        tone[i] = (float) (0.5 * std::sin (2.0 * dsp::pi * 1000.0 * i / workRate));
        for (int h = 1; h < 20; ++h) hum[i] += (float) (0.2 / h * std::sin (2.0 * dsp::pi * 110.0 * h * i / workRate));
        inverted[i] = 0.7f + 0.1f * tone[i]; // a constant offset under a quiet tone
    }
    click[1000] = 0.9f;
    sounds.push_back ({ "pure tone", tone });
    sounds.push_back ({ "hum", hum });
    sounds.push_back ({ "offset", inverted });
    sounds.push_back ({ "one single sample", click });
    sounds.push_back ({ "5 ms file", std::vector<float> (hum.begin(), hum.begin() + at (0.005)) });
    // A recording without anything above 3 kHz (an old phone): the hats still need their highs.
    sounds.push_back ({ "dull recording", dsp::readResampled (noise (2.0, 0.3), 0.0, 1.0 / 7.0, at (2.0)) });

    for (auto& [name, audio] : sounds)
    {
        const auto sound = SoundAnalyzer::analyse (audio);
        check (sound.usable(), name + ": usable");
        if (! sound.usable()) continue;
        for (int d = 0; d < numDrums; ++d)
            for (float drumness : { 0.0f, 0.7f, 1.0f })
            {
                const auto what = name + ", " + info ((Drum) d).name + " at " + juce::String (drumness, 1);
                const auto& m = sound.moments[(size_t) sound.choices[(size_t) d].front()];
                const auto drum = DrumMaker::make (sound, m, (Drum) d, { drumness, 0.0f, 1.0f });
                bool finite = true;
                for (float v : drum) finite = finite && std::isfinite (v);
                check (finite, what + ": only real numbers");
                check (std::abs (dsp::toDb (dsp::peak (drum)) - info ((Drum) d).peakDb) < 0.1f, what + ": at its level");
                check (drum.size() > 200 && drum.size() < (size_t) at (4.0), what + ": a sensible length, not " + juce::String ((int) drum.size()));
                check (std::abs (drum.back()) < 0.002f, what + ": ends silently");
                if (drumness < 1.0f) continue;
                if ((Drum) d == Drum::kick)
                {
                    check (share (drum, 30.0, 180.0) > -2.0, what + ": lives in the lows");
                    const double f = strongest (drum, std::min (at (0.12), (int) drum.size() / 4), 30.0, 200.0);
                    check (f > 30.0 && f < 85.0, what + ": settles low, not at " + juce::String (f, 1) + " Hz");
                }
                if ((Drum) d == Drum::closedHat || (Drum) d == Drum::openHat)
                {
                    check (share (drum, 4000.0, 20000.0) > -2.5, what + ": lives in the highs");
                    check (share (drum, 0.0, 300.0) < -20.0, what + ": no rumble (" + juce::String (share (drum, 0.0, 300.0), 1) + " dB)");
                }
                if ((Drum) d == Drum::snare)
                    check (share (drum, 120.0, 600.0) > -9.0 && share (drum, 1500.0, 12000.0) > -14.0, what + ": body and rattle");
            }
    }
    check (! SoundAnalyzer::analyse (std::vector<float> ((size_t) at (1.0), 0.0f)).usable(), "silence isn't usable");
    check (! SoundAnalyzer::analyse ({}).usable(), "nothing isn't usable");
}

// A drum made from what comes before a hit never contains that hit, however quiet the part before it is
// (it's made louder, so even a few milliseconds of the hit would stand out).
void testNextHitStaysOut()
{
    auto x = noise (2.5, 0.002);
    addHit (x, 0.50, 700.0, 0.12, 0.60);
    addHit (x, 1.00, 0.0, 0.9, 0.40);
    const auto sound = SoundAnalyzer::analyse (x);
    int hit = (int) x.size();
    for (auto& m : sound.moments)
        if (m.start > at (0.99)) hit = std::min (hit, m.start);
    check (std::abs (hit - at (1.0)) < at (0.006), "finds the loud hit");
    auto without = sound; // the same sound, with silence from the hit on
    std::fill (without.audio.begin() + hit, without.audio.end(), 0.0f);

    for (double place : { 0.5, 0.7, 0.85, 0.93, 0.97 })
    {
        const auto m = SoundAnalyzer::momentAt (sound, at (place)), same = SoundAnalyzer::momentAt (without, at (place));
        const auto what = "from " + juce::String (place, 2) + " s, just before a hit";
        check (m.start + m.length <= hit, what + ": ends before it");
        check (std::abs (m.centroid - same.centroid) < 1.0f && std::abs (m.pitch - same.pitch) < 0.5f && std::abs (m.levelDb - same.levelDb) < 0.1f, what + ": described without it");
        for (int d = 0; d < numDrums; ++d)
            for (float drumness : { 0.0f, 0.5f, 1.0f })
                for (float tune : { -7.0f, 0.0f, 12.0f })
                {
                    const Shape shape { drumness, tune, 2.0f };
                    const auto a = DrumMaker::make (sound, m, (Drum) d, shape), b = DrumMaker::make (without, m, (Drum) d, shape);
                    float most = 0.0f;
                    for (size_t i = 0; i < std::max (a.size(), b.size()); ++i)
                        most = std::max (most, std::abs ((i < a.size() ? a[i] : 0.0f) - (i < b.size() ? b[i] : 0.0f)));
                    check (most < 0.001f, what + ", " + info ((Drum) d).name + " at " + juce::String (drumness, 1) + ", tuned " + juce::String (tune) + ": without it (" + juce::String (most, 3) + ")");
                }
    }
}

// What the plugin is for: another sound has to make another kit. Compares the same drum made from very
// different sounds, by its loudness per octave and over time, as a picture.
void testEverySoundMakesItsOwnKit()
{
    auto thud = noise (1.0, 0.001), hiss = thud, bird = thud, voice = thud;
    addHit (thud, 0.2, 90.0, 0.8, 0.25);
    addHit (hiss, 0.2, 0.0, 0.6, 0.7);
    for (int i = 0; i < at (0.5); ++i)
    {
        const double t = i / workRate, fade = std::min ({ 1.0, t / 0.005, (0.5 - t) / 0.1 });
        bird[(size_t) (at (0.2) + i)] += (float) (0.6 * fade * std::sin (2.0 * dsp::pi * (3000.0 * t + 25.0 * std::sin (2.0 * dsp::pi * 18.0 * t))));
        for (int h = 1; h < 25; ++h) voice[(size_t) (at (0.2) + i)] += (float) (0.25 * fade / (1.0 + std::abs (h - 5)) * std::sin (2.0 * dsp::pi * 140.0 * h * t));
    }
    const auto picture = [] (const std::vector<float>& x)
    {
        std::vector<double> levels;
        double top = -200.0;
        for (double from : { 0.0, 0.015, 0.045, 0.1, 0.2 })
        {
            const auto a = (size_t) at (from), b = std::min (x.size(), (size_t) at (from * 2.0 + 0.015));
            const std::vector<float> piece (x.begin() + (std::ptrdiff_t) std::min (a, x.size()), x.begin() + (std::ptrdiff_t) std::max (std::min (a, x.size()), b));
            double all = 1.0e-12;
            for (float v : piece) all += (double) v * v;
            for (double f = 44.0; f < 16000.0; f *= 2.0) { levels.push_back (10.0 * std::log10 (all / at (from + 0.015)) + share (piece, f, f * 2.0)); top = std::max (top, levels.back()); }
        }
        for (auto& l : levels) l = std::max (l - top, -45.0);
        return levels;
    };
    std::vector<Sound> sounds;
    for (auto* s : { &thud, &hiss, &bird, &voice }) sounds.push_back (SoundAnalyzer::analyse (*s));
    for (int d = 0; d < numDrums; ++d)
    {
        std::vector<std::vector<double>> pictures;
        for (auto& s : sounds) pictures.push_back (picture (DrumMaker::make (s, SoundAnalyzer::momentAt (s, at (0.2)), (Drum) d, {})));
        double sum = 0.0, pairs = 0.0;
        for (size_t i = 0; i < pictures.size(); ++i)
            for (size_t j = 0; j < i; ++j, pairs += 1.0)
            {
                double e = 0.0;
                for (size_t k = 0; k < pictures[i].size(); ++k) e += std::pow (pictures[i][k] - pictures[j][k], 2.0);
                sum += std::sqrt (e / (double) pictures[i].size());
            }
        std::cout << "        " << info ((Drum) d).name << "s differ by " << juce::String (sum / pairs, 1) << " dB\n";
        check (sum / pairs > 7.0, juce::String (info ((Drum) d).name) + "s from different sounds differ (" + juce::String (sum / pairs, 1) + " dB)");
    }
}

void testSettings()
{
    auto x = noise (2.0, 0.002);
    addHit (x, 0.5, 330.0, 0.7, 0.8);
    addHit (x, 1.2, 0.0, 0.5, 0.3);
    const auto sound = SoundAnalyzer::analyse (x);
    const auto m = SoundAnalyzer::momentAt (sound, at (0.5));

    const auto a = DrumMaker::make (sound, m, Drum::snare, {}), b = DrumMaker::make (sound, m, Drum::snare, {});
    check (a == b, "the same settings make exactly the same drum");

    // All the way to "original", it's the sound itself.
    const auto original = DrumMaker::make (sound, m, Drum::tom, { 0.0f, 0.0f, 1.0f });
    double dot = 0.0, e1 = 0.0, e2 = 0.0;
    for (int i = 0; i < at (0.2); ++i)
    {
        const double p = original[(size_t) i], q = sound.audio[(size_t) (m.start + i)];
        dot += p * q; e1 += p * p; e2 += q * q;
    }
    check (dot / std::sqrt (e1 * e2) > 0.98, "at 0 it's the original sound (match " + juce::String (dot / std::sqrt (e1 * e2), 3) + ")");

    const auto pitch = [&] (float semitones) { return strongest (DrumMaker::make (sound, m, Drum::tom, { 1.0f, semitones, 1.0f }), at (0.1), 40.0, 400.0); };
    const double normal = pitch (0.0f);
    check (std::abs (normal - 165.0) < 5.0, "the tom is in the sound's key: 330 Hz becomes 165, not " + juce::String (normal, 1));
    check (std::abs (pitch (12.0f) / normal - 2.0) < 0.06, "tune +12 is an octave up");

    // The equaliser: turning up or down a part of the drum does that, and leaves the rest.
    const auto toned = [&] (int point, float db) { Shape s { 1.0f, 0.0f, 1.0f }; s.tone.points[(size_t) point].db = db; return DrumMaker::make (sound, m, Drum::snare, s); };
    check (share (toned (0, 12.0f), 20.0, 120.0) > share (toned (0, -12.0f), 20.0, 120.0) + 12.0, "the low point turns the lows up and down");
    check (share (toned (2, 12.0f), 6000.0, 20000.0) > share (toned (2, -12.0f), 6000.0, 20000.0) + 12.0, "the high point turns the highs up and down");
    check (std::abs (DrumMaker::filters ({ { { { 120.0f, 0.0f }, { 1000.0f, 9.0f }, { 6000.0f, 0.0f } } } })[1].gainDb (1000.0, workRate) - 9.0) < 0.01, "the middle point does what its number says");

    const auto lengthAt = [&] (float l) { return (double) DrumMaker::make (sound, m, Drum::openHat, { 1.0f, 0.0f, l }).size(); };
    check (lengthAt (2.0f) > 1.6 * lengthAt (1.0f) && lengthAt (0.5f) < 0.65 * lengthAt (1.0f), "length makes it longer and shorter");
}

void testSampler()
{
    PadSampler sampler;
    sampler.setHuman (false);
    const auto ones = std::make_shared<const Sample> (Sample ((size_t) at (0.5), 0.5f));
    for (int p = 0; p < numDrums; ++p) { sampler.setSample (p, ones); sampler.setLevel (p, 1.0f); }
    for (double rate : { 44100.0, 48000.0, 96000.0 })
    {
        sampler.prepare (rate);
        juce::AudioBuffer<float> out (2, 512);
        juce::MidiBuffer midi;
        midi.addEvent (juce::MidiMessage::noteOn (10, 36, 1.0f), 100);
        out.clear();
        sampler.render (out, midi, 120.0);
        check (std::abs (out.getSample (0, 99)) < 1.0e-6f && std::abs (out.getSample (0, 103) - 0.5f) < 0.07f, "a note starts on its own sample");
        check (std::abs (out.getSample (1, 300) - 0.5f) < 0.01f, "both channels play");
        int played = 512;
        midi.clear();
        for (; played < (int) rate; played += 512)
        {
            out.clear();
            sampler.render (out, midi, 120.0);
            if (out.getMagnitude (0, 512) < 0.01f) break;
        }
        check (std::abs (played / rate - 0.5) < 0.03, "a drum lasts as long at " + juce::String (rate) + " Hz");
    }

    // The closed hat closes the open one.
    sampler.prepare (44100.0);
    juce::AudioBuffer<float> out (1, 4096);
    juce::MidiBuffer midi;
    midi.addEvent (juce::MidiMessage::noteOn (10, 46, 1.0f), 0);
    midi.addEvent (juce::MidiMessage::noteOn (10, 42, 1.0f), 1000);
    out.clear();
    sampler.render (out, midi, 120.0);
    check (std::abs (out.getSample (0, 900) - 0.5f) < 0.01f && std::abs (out.getSample (0, 2000) - 0.5f) < 0.01f, "the closed hat cuts the open hat");

    int silent = 0;
    for (int note = 35; note <= 81; ++note) silent += PadSampler::hitForNote (note).pad < 0 ? 1 : 0;
    check (silent == 0, "every General MIDI drum note plays something");
    check (PadSampler::hitForNote (20).pad < 0 && PadSampler::hitForNote (100).pad < 0, "other notes don't");

    // The demo beat plays, at the tempo it's given.
    sampler.prepare (44100.0);
    sampler.setBeat (true);
    out.clear();
    midi.clear();
    sampler.render (out, midi, 120.0);
    check (out.getMagnitude (0, 4096) > 0.4f, "the demo beat plays");
    sampler.setBeat (false);

    // Human feel: every hit a little different, soft ones duller, and yet the same every time a song is rendered.
    Sample noise ((size_t) at (0.05));
    dsp::Random random (7);
    for (auto& v : noise) v = (float) random.bipolar();
    sampler.setSample (1, std::make_shared<const Sample> (noise));
    const auto played = [&] (bool human, float second)
    {
        sampler.setHuman (human);
        sampler.prepare (44100.0);
        juce::AudioBuffer<float> all (1, at (0.4));
        all.clear();
        juce::MidiBuffer notes;
        notes.addEvent (juce::MidiMessage::noteOn (10, 38, 1.0f), 0);
        notes.addEvent (juce::MidiMessage::noteOn (10, 38, second), at (0.2));
        sampler.render (all, notes, 120.0);
        return std::pair { Sample (all.getReadPointer (0), all.getReadPointer (0) + at (0.05)), Sample (all.getReadPointer (0) + at (0.2), all.getReadPointer (0) + at (0.25)) };
    };
    const auto exact = played (false, 1.0f), alive = played (true, 1.0f), soft = played (true, 0.4f);
    const auto level = [] (const Sample& x) { return dsp::toDb (dsp::rms (x.data(), (int) x.size())); };
    check (exact.first == exact.second, "without human feel two hits are the same");
    check (alive.first != alive.second && std::abs (level (alive.first) - level (alive.second)) < 1.8f, "with it they differ, a little");
    check (played (true, 1.0f) == alive, "but the same way every time");
    check (share (soft.second, 8000.0, 20000.0) < share (soft.first, 8000.0, 20000.0) - 3.0, "a soft hit is duller");
}

void testFiles (const juce::File& clips)
{
    // Three knocks, 0.5 s apart from 0.25 s on, as a phone would save them.
    int read = 0;
    for (auto name : { "memo.m4a", "clip.mp4", "clip.mov", "knocks.mp3", "knocks-stereo-48k.wav" })
    {
        const auto file = clips.getChildFile (name);
        const auto r = MediaReader::read (file);
        check (r.error.isEmpty(), juce::String (name) + ": opens (" + r.error + ")");
        if (r.error.isNotEmpty()) continue;
        ++read;
        check (std::abs (r.audio.size() / workRate - 2.0) < 0.15, juce::String (name) + ": 2 seconds, not " + juce::String (r.audio.size() / workRate, 2));
        const auto sound = SoundAnalyzer::analyse (r.audio);
        for (double t : { 0.25, 0.75, 1.25 })
        {
            double nearest = 1.0;
            for (auto& m : sound.moments) nearest = std::min (nearest, std::abs (m.start / workRate - t));
            check (nearest < 0.06, juce::String (name) + ": the knock at " + juce::String (t) + " s is there (off by " + juce::String (nearest * 1000.0, 0) + " ms)");
        }
        check (MediaReader::canRead (file), juce::String (name) + ": can be dropped");
    }
    std::cout << read << " of 5 kinds of file read\n";

    const juce::TemporaryFile temp (".mp4"), empty (".wav");
    temp.getFile().replaceWithText ("this is not a video");
    empty.getFile().create();
    check (MediaReader::read (temp.getFile()).error.isNotEmpty(), "a broken video gives a message");
    check (MediaReader::read (empty.getFile()).error.isNotEmpty(), "an empty file gives a message");
    check (MediaReader::read (clips.getChildFile ("silent-video.mp4")).error.isNotEmpty(), "a video without sound gives a message");

    const juce::TemporaryFile wav (".wav");
    const auto x = noise (0.5, 0.4);
    check (MediaReader::writeWav (wav.getFile(), x), "writes a WAV");
    const auto back = MediaReader::read (wav.getFile()).audio;
    float worst = back.size() == x.size() ? 0.0f : 1.0f;
    for (size_t i = 0; i < std::min (x.size(), back.size()); ++i) worst = std::max (worst, std::abs (x[i] - back[i]));
    check (worst < 1.0e-5f, "a WAV reads back the same");
}
} // namespace

int main (int argc, char* argv[])
{
    // AtdEngineTest [folder with media] [part]: everything, or one part, to run the parts side by side.
    const int only = argc > 2 ? juce::String (argv[2]).getIntValue() : 0;
    const std::function<void()> parts[] = { testFindingMoments, testDrumsFromAnything, testNextHitStaysOut, testEverySoundMakesItsOwnKit, testSettings, testSampler,
                                            [&] { if (argc > 1) testFiles (juce::File::getCurrentWorkingDirectory().getChildFile (juce::String (argv[1]))); } };
    for (int i = 0; i < (int) std::size (parts); ++i)
        if (only == 0 || only == i + 1) parts[i]();
    std::cout << (failures == 0 ? "All engine checks passed\n" : juce::String (failures) + " checks FAILED\n");
    return failures == 0 ? 0 : 1;
}
