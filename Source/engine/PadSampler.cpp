#include "PadSampler.h"

namespace atd
{
PadSampler::Hit PadSampler::hitForNote (int note)
{
    const auto pad = [] (Drum d, float semitones = 0.0f) { return Hit { (int) d, semitones }; };
    switch (note)
    {
        case 35: case 36:                               return pad (Drum::kick);
        case 38: case 40:                               return pad (Drum::snare);
        case 39:                                        return pad (Drum::clap);
        case 42: case 44:                               return pad (Drum::closedHat);
        case 46:                                        return pad (Drum::openHat);
        // One tom, played higher and lower for the six toms of a General MIDI kit.
        case 41:                                        return pad (Drum::tom, -5.0f);
        case 43:                                        return pad (Drum::tom, -3.0f);
        case 45:                                        return pad (Drum::tom);
        case 47:                                        return pad (Drum::tom, 2.0f);
        case 48:                                        return pad (Drum::tom, 4.0f);
        case 50:                                        return pad (Drum::tom, 7.0f);
        case 37: case 54: case 56: case 58:             return pad (Drum::perc);
        case 49: case 51: case 52: case 53:
        case 55: case 57: case 59:                      return pad (Drum::crash);
        default:                                        break;
    }
    if (note >= 60 && note <= 81) // the rest of General MIDI's percussion
        return pad (Drum::perc);
    return {};
}

void PadSampler::prepare (double sampleRate)
{
    rate = sampleRate > 0.0 ? sampleRate : 44100.0;
    for (auto& v : voices) v.pad = -1;
    beatPlaying = false;
    random = dsp::Random (1); // the same song sounds the same every time it's rendered
}

void PadSampler::setSample (int pad, SamplePtr sample)
{
    const juce::SpinLock::ScopedLockType guard (lock);
    std::swap (pads[(size_t) pad], sample);
}

void PadSampler::fadeActivity (float factor)
{
    for (auto& l : lights) l = l.load() * factor;
}

void PadSampler::start (int pad, float velocity, float semitones, int wait)
{
    SamplePtr sample;
    {
        const juce::SpinLock::ScopedTryLockType guard (lock);
        if (! guard.isLocked()) return; // a new sample is being put in this very moment
        sample = pads[(size_t) pad];
    }
    if (sample == nullptr || sample->empty())
        return;

    // A pad's previous hit makes way for the next one, and the closed hi-hat closes the open one.
    for (auto& v : voices)
        if (v.pad == pad || (v.pad == (int) Drum::openHat && pad == (int) Drum::closedHat))
            v.fadeStep = (float) (1.0 / ((v.pad == pad ? 0.03 : 0.012) * rate));

    Voice* free = nullptr;
    for (auto& v : voices)
        if (v.pad < 0) { free = &v; break; }
    if (free == nullptr) // all busy: take the one that's furthest along
        free = &*std::max_element (voices.begin(), voices.end(), [] (auto& a, auto& b) { return a.position < b.position; });

    free->sample = std::move (sample);
    free->pad = pad;
    free->position = 0.0;
    free->step = workRate / rate * std::pow (2.0, semitones / 12.0);
    free->gain = std::pow (juce::jlimit (0.0f, 1.0f, velocity), 1.4f);
    free->fade = 1.0f;
    free->fadeStep = 0.0f;
    free->open = 1.0f;
    free->last = 0.0f;
    free->wait = wait;
    if (human)
    {
        free->step *= std::pow (2.0, 0.18 * random.bipolar() / 12.0);
        free->gain *= dsp::toGain (0.8 * random.bipolar());
        // How far a hit opens up depends on how hard it is: from about 2 kHz to everything.
        const double hard = juce::jlimit (0.0, 1.0, velocity + 0.06 * random.bipolar());
        if (hard < 0.97) free->open = (float) (1.0 - std::exp (-2.0 * dsp::pi * 1800.0 * std::pow (11.0, hard) / rate));
    }
    lights[(size_t) pad] = 0.35f + 0.65f * velocity;
}

void PadSampler::renderVoices (juce::AudioBuffer<float>& output, int from, int count)
{
    if (count <= 0)
        return;
    for (auto& v : voices)
    {
        if (v.pad < 0)
            continue;
        const auto& s = *v.sample;
        const int n = (int) s.size();
        const float gain = v.gain * levels[(size_t) v.pad].load();
        const int late = std::min (count, v.wait);
        v.wait -= late;
        for (int i = late; i < count; ++i)
        {
            const int p = (int) v.position;
            if (p >= n || v.fade <= 0.0f)
            {
                // It keeps its reference to the sample until the voice is used again. Whoever put the
                // sample in holds on to it at least that long, so nothing is freed here.
                v.pad = -1;
                break;
            }
            // Four-point interpolation, for hosts that don't run at 44.1 kHz.
            const float t = (float) (v.position - p);
            const float a = p > 0 ? s[(size_t) p - 1] : 0.0f, b = s[(size_t) p];
            const float c = p + 1 < n ? s[(size_t) p + 1] : 0.0f, d = p + 2 < n ? s[(size_t) p + 2] : 0.0f;
            const float read = b + 0.5f * t * (c - a + t * (2.0f * a - 5.0f * b + 4.0f * c - d + t * (3.0f * (b - c) + d - a)));
            const float value = v.last += v.open * (read - v.last);
            for (int ch = 0; ch < output.getNumChannels(); ++ch)
                output.addSample (ch, from + i, value * gain * v.fade);
            v.position += v.step;
            v.fade -= v.fadeStep;
        }
    }
}

// Two bars that use the whole kit, so a new sound can be judged as a beat straight away.
void PadSampler::playBeatStep (int step)
{
    struct Row { Drum drum; const char* steps; }; // 1..9 = how hard
    static constexpr Row rows[] = {
        { Drum::kick,      "9..4..7...9.....9..4..7...9..5.." },
        { Drum::snare,     "....9.......9..3....9.......9..." },
        { Drum::clap,      "....6...............6.......6..." },
        { Drum::closedHat, "7.4.7.4.7.4.7.4.7.4.7.4.7.4.7445" },
        { Drum::openHat,   "..............6................." },
        { Drum::tom,       "...........................6.75." },
        { Drum::perc,      ".......5..5............5..5....." },
        { Drum::crash,     "7..............................." },
    };
    // Nobody plays exactly on the line, and the notes in between come a little late.
    for (auto& r : rows)
        if (r.steps[step] != '.')
        {
            const double late = human ? (step % 2 == 1 ? 0.012 : 0.0) + (r.drum == Drum::kick ? 0.002 : 0.006) * random.uniform() : 0.0;
            start ((int) r.drum, (float) (r.steps[step] - '0') / 9.0f, 0.0f, (int) (late * rate));
        }
}

void PadSampler::render (juce::AudioBuffer<float>& output, const juce::MidiBuffer& midi, double bpm)
{
    const int clicked = clicks.exchange (0);
    for (int p = 0; p < numDrums; ++p)
        if ((clicked & (1 << p)) != 0) start (p, 1.0f, 0.0f);

    const int total = output.getNumSamples();
    const bool beat = beatWanted;
    if (beat && ! beatPlaying) { untilStep = 0.0; beatStep = 0; }
    beatPlaying = beat;
    const double stepLength = rate * 60.0 / juce::jlimit (40.0, 300.0, bpm > 0.0 ? bpm : 120.0) / 4.0;

    // Renders up to `to`, starting the demo beat's hits on their exact samples on the way.
    int done = 0;
    const auto renderUntil = [&] (int to)
    {
        while (beat && untilStep < to)
        {
            const int at = std::max (done, (int) untilStep);
            renderVoices (output, done, at - done);
            done = at;
            playBeatStep (beatStep);
            beatStep = (beatStep + 1) % 32;
            untilStep += stepLength;
        }
        renderVoices (output, done, to - done);
        done = to;
    };
    for (const auto message : midi)
    {
        const auto m = message.getMessage();
        const int at = juce::jlimit (0, total, message.samplePosition);
        if (m.isNoteOn())
        {
            if (const auto hit = hitForNote (m.getNoteNumber()); hit.pad >= 0)
            {
                renderUntil (at);
                start (hit.pad, m.getFloatVelocity(), hit.semitones);
            }
        }
        else if (m.isAllSoundOff())
        {
            renderUntil (at);
            for (auto& v : voices) v.fadeStep = (float) (1.0 / (0.006 * rate));
        }
    }
    renderUntil (total);
    if (beat) untilStep -= total;
}
} // namespace atd
