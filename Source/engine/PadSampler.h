#pragma once

#include "core/Drums.h"
#include "core/Dsp.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <atomic>
#include <memory>

namespace atd
{
// A finished drum: mono, at workRate.
using Sample = std::vector<float>;
using SamplePtr = std::shared_ptr<const Sample>;

// Plays the kit, from MIDI (General MIDI drum notes), clicks in the window, or its own demo beat.
class PadSampler
{
public:
    struct Hit { int pad = -1; float semitones = 0.0f; };
    static Hit hitForNote (int note); // pad -1: nothing on this note

    void prepare (double sampleRate);

    // Any thread but the audio thread. Whoever calls this must hold on to the sample it replaces until
    // nothing else does, so the audio thread never frees memory.
    void setSample (int pad, SamplePtr sample);

    void trigger (int pad) { clicks.fetch_or (1 << pad); }        // any thread
    void setBeat (bool on) { beatWanted = on; }                    // any thread
    bool isBeatOn() const { return beatWanted; }
    void setLevel (int pad, float gain) { levels[(size_t) pad] = gain; }

    // On: no two hits are quite the same, and soft ones are duller, as when somebody plays. Off: every hit
    // is an exact copy.
    void setHuman (bool on) { human = on; }                        // any thread

    // Audio thread. Adds to `output` (every channel gets the same). `bpm` is the demo beat's tempo.
    void render (juce::AudioBuffer<float>& output, const juce::MidiBuffer& midi, double bpm);

    // 1 when a pad is hit, fading out: the window lights the pads up with it.
    float activity (int pad) const { return lights[(size_t) pad].load(); }
    void fadeActivity (float factor);

private:
    struct Voice
    {
        SamplePtr sample;
        int pad = -1;
        double position = 0.0, step = 1.0;
        float gain = 0.0f;
        float fade = 1.0f, fadeStep = 0.0f; // fadeStep > 0: being cut off
        float open = 1.0f, last = 0.0f;     // a low-pass: 1 lets everything through
        int wait = 0;                       // samples until it begins
    };

    void start (int pad, float velocity, float semitones, int wait = 0);
    void renderVoices (juce::AudioBuffer<float>& output, int from, int count);
    void playBeatStep (int step);

    double rate = 44100.0;
    juce::SpinLock lock; // guards `pads`
    std::array<SamplePtr, numDrums> pads;
    std::array<Voice, 24> voices;
    std::array<std::atomic<float>, numDrums> lights {}, levels {};
    std::atomic<int> clicks { 0 };
    std::atomic<bool> beatWanted { false }, human { true };
    dsp::Random random { 1 };
    bool beatPlaying = false;
    double untilStep = 0.0; // samples until the demo beat's next sixteenth
    int beatStep = 0;
};
} // namespace atd
