#pragma once

#include "core/Drums.h"
#include "engine/PadSampler.h"

#include <juce_audio_processors/juce_audio_processors.h>

// The kit as the window shows it. Everything big is shared, so it's cheap to copy.
struct Kit
{
    enum class Status { empty, loading, ready };

    struct Pad
    {
        int choice = 0;       // which of the sound's best moments for this drum
        int customStart = -1; // or a place the user pointed at (samples), when 0 or more
        int customLength = 0; // how much from there, when the user chose that too
        atd::Moment moment;   // where it is now
        atd::SamplePtr sample;
        double speed = 1.0;   // how fast the sound is played in it: 0.1 = ten times slower than recorded
    };

    Status status = Status::empty;
    juce::String name;              // the sound's file name, without extension
    juce::String error;             // why the last file didn't load
    double fileSeconds = 0.0;
    bool shortened = false;         // only the first three minutes were used
    std::shared_ptr<const atd::Sound> sound;
    std::array<Pad, atd::numDrums> pads;
};

class DrumAudioProcessor : public juce::AudioProcessor,
                           public juce::ChangeBroadcaster,
                           private juce::Timer
{
public:
    DrumAudioProcessor();
    ~DrumAudioProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 3.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    //==============================================================================
    // For the window (message thread). A change message is sent whenever the kit changes.
    Kit getKit() const;
    void loadFile (const juce::File&);
    void stepChoice (int pad, int delta);        // the next or previous of the best moments
    // Any place in the sound, and optionally exactly how much of it. Lands on the start of a hit that's
    // at most `snap` samples away.
    void setMoment (int pad, int sample, int length = 0, int snap = (int) (0.02 * atd::workRate));
    void shuffle();                              // another of the best moments for every pad
    void play (int pad) { sampler.trigger (pad); }
    void setBeat (bool on) { sampler.setBeat (on); }
    bool isBeatOn() const { return sampler.isBeatOn(); }
    float activity (int pad) const { return sampler.activity (pad); }
    void fadeActivity (float factor) { sampler.fadeActivity (factor); }
    bool isBusy() const { return pool.getNumJobs() > 0 || changed.load() != 0; } // still making drums

    juce::String padFileName (int pad) const;
    juce::File writePad (int pad, const juce::File& folder) const; // the file, or File() if it failed
    juce::File exportKit (const juce::File& parent) const;         // the new folder, or File()
    static juce::File dragFolder(); // where a pad is written while it's dragged into the DAW

    // `what`: "tune", "length", "level", or the equaliser's "low", "mid" and "high" (dB) and "lowHz", "midHz", "highHz"
    static juce::String padParameter (int pad, const char* what);
    juce::AudioProcessorValueTreeState parameters;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout layout();
    struct Watcher; // notices when a setting that needs a pad to be made again changes

    void timerCallback() override;
    atd::Shape shapeFor (int pad) const;
    void remake (int pads);   // a bit per pad: make them again in the background
    void moveTo (int pad);    // works out the pad's moment from its choice or custom place (kitLock held)
    void setSample (int pad, atd::SamplePtr, double speed); // (kitLock held)

    mutable juce::CriticalSection kitLock;
    Kit kit;
    juce::MemoryBlock packedSound; // the sound as FLAC, for saving in the project
    int generation = 0;            // goes up with every new sound: results for an older one are dropped
    std::array<int, atd::numDrums> version {}; // the same per pad

    atd::PadSampler sampler;
    std::vector<atd::SamplePtr> retired; // replaced samples a voice may still be playing
    std::unique_ptr<Watcher> watcher;
    std::atomic<int> changed { 0 }; // pads whose settings changed
    std::atomic<float>* volume = nullptr;
    std::atomic<float>* human = nullptr;
    juce::LinearSmoothedValue<float> gain;
    std::array<std::atomic<float>*, atd::numDrums> levels {};
    juce::ThreadPool pool { 1 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DrumAudioProcessor)
};
