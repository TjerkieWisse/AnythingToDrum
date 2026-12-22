#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "core/DrumMaker.h"
#include "core/SoundAnalyzer.h"
#include "media/MediaReader.h"

using namespace atd;

namespace
{
// Audio in the project file: lossless, about half the size.
juce::MemoryBlock pack (const std::vector<float>& audio)
{
    juce::MemoryBlock block;
    if (audio.empty())
        return block;
    juce::FlacAudioFormat flac;
    auto* stream = new juce::MemoryOutputStream (block, false);
    std::unique_ptr<juce::AudioFormatWriter> writer (flac.createWriterFor (stream, workRate, 1, 24, {}, 5));
    if (writer == nullptr) { delete stream; return {}; }
    const float* channels[] = { audio.data() };
    writer->writeFromFloatArrays (channels, 1, (int) audio.size());
    writer.reset(); // writes the end, and the stream trims the block
    return block;
}

std::vector<float> unpack (const juce::MemoryBlock* block)
{
    if (block == nullptr || block->isEmpty())
        return {};
    juce::FlacAudioFormat flac;
    std::unique_ptr<juce::AudioFormatReader> reader (flac.createReaderFor (new juce::MemoryInputStream (*block, false), true));
    if (reader == nullptr || reader->lengthInSamples <= 0 || (double) reader->lengthInSamples > (MediaReader::maxSeconds + 10.0) * workRate)
        return {};
    juce::AudioBuffer<float> buffer (1, (int) reader->lengthInSamples);
    reader->read (&buffer, 0, buffer.getNumSamples(), 0, true, false);
    return { buffer.getReadPointer (0), buffer.getReadPointer (0) + buffer.getNumSamples() };
}

SamplePtr makeSample (const Sound& sound, const Moment& m, int pad, Shape shape)
{
    return std::make_shared<const Sample> (DrumMaker::make (sound, m, (Drum) pad, shape));
}
} // namespace

//==============================================================================
struct DrumAudioProcessor::Watcher : juce::AudioProcessorValueTreeState::Listener
{
    explicit Watcher (DrumAudioProcessor& p) : owner (p)
    {
        owner.parameters.addParameterListener ("drumness", this);
        for (int i = 0; i < numDrums; ++i)
            for (auto* what : { "tune", "length" }) owner.parameters.addParameterListener (padParameter (i, what), this);
    }
    ~Watcher() override
    {
        owner.parameters.removeParameterListener ("drumness", this);
        for (int i = 0; i < numDrums; ++i)
            for (auto* what : { "tune", "length" }) owner.parameters.removeParameterListener (padParameter (i, what), this);
    }
    // Can come from the audio thread (automation), so it only leaves a note for the timer.
    void parameterChanged (const juce::String& id, float) override
    {
        if (id == "drumness") { owner.changed.fetch_or ((1 << numDrums) - 1); return; }
        for (int i = 0; i < numDrums; ++i)
            if (id == padParameter (i, "tune") || id == padParameter (i, "length")) owner.changed.fetch_or (1 << i);
    }
    DrumAudioProcessor& owner;
};

juce::String DrumAudioProcessor::padParameter (int pad, const char* what) { return "pad" + juce::String (pad + 1) + "_" + what; }

juce::AudioProcessorValueTreeState::ParameterLayout DrumAudioProcessor::layout()
{
    using Float = juce::AudioParameterFloat;
    using Attributes = juce::AudioParameterFloatAttributes;
    juce::AudioProcessorValueTreeState::ParameterLayout l;
    const auto number = [] (int decimals, juce::String unit, bool sign = false)
    {
        return Attributes().withLabel (unit).withStringFromValueFunction ([=] (float v, int)
        {
            const auto text = juce::String (v, decimals);
            return (sign && v > 0.0f ? "+" + text : text);
        });
    };
    l.add (std::make_unique<Float> (juce::ParameterID ("drumness", 1), "Original to drum", juce::NormalisableRange<float> (0.0f, 100.0f, 1.0f), 70.0f, number (0, "%")));
    l.add (std::make_unique<Float> (juce::ParameterID ("volume", 1), "Volume", juce::NormalisableRange<float> (-48.0f, 6.0f, 0.1f, 2.0f), -4.0f, number (1, "dB", true)));
    for (int i = 0; i < numDrums; ++i)
    {
        const juce::String name (info ((Drum) i).name);
        l.add (std::make_unique<Float> (juce::ParameterID (padParameter (i, "tune"), 1), name + " tune", juce::NormalisableRange<float> (-12.0f, 12.0f, 0.5f), 0.0f, number (1, "st", true)));
        juce::NormalisableRange<float> times (0.3f, 3.0f, 0.01f);
        times.setSkewForCentre (1.0f);
        l.add (std::make_unique<Float> (juce::ParameterID (padParameter (i, "length"), 1), name + " length", times, 1.0f, number (2, "x")));
        l.add (std::make_unique<Float> (juce::ParameterID (padParameter (i, "level"), 1), name + " level", juce::NormalisableRange<float> (-24.0f, 6.0f, 0.1f, 2.0f), 0.0f, number (1, "dB", true)));
    }
    return l;
}

DrumAudioProcessor::DrumAudioProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      parameters (*this, nullptr, "settings", layout())
{
    volume = parameters.getRawParameterValue ("volume");
    for (int i = 0; i < numDrums; ++i) levels[(size_t) i] = parameters.getRawParameterValue (padParameter (i, "level"));
    watcher = std::make_unique<Watcher> (*this);
    startTimer (40);
}

DrumAudioProcessor::~DrumAudioProcessor()
{
    stopTimer();
    pool.removeAllJobs (true, 30000);
}

void DrumAudioProcessor::prepareToPlay (double sampleRate, int)
{
    sampler.prepare (sampleRate);
    gain.reset (sampleRate, 0.03);
    gain.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (volume->load(), -47.9f));
}

bool DrumAudioProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    return l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo() || l.getMainOutputChannelSet() == juce::AudioChannelSet::mono();
}

void DrumAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    const juce::ScopedNoDenormals noDenormals;
    buffer.clear();
    double bpm = 120.0;
    if (auto* host = getPlayHead())
        if (const auto position = host->getPosition())
            if (const auto tempo = position->getBpm()) bpm = *tempo;
    for (int i = 0; i < numDrums; ++i) sampler.setLevel (i, juce::Decibels::decibelsToGain (levels[(size_t) i]->load(), -100.0f));
    sampler.render (buffer, midi, bpm);
    gain.setTargetValue (juce::Decibels::decibelsToGain (volume->load(), -47.9f));
    gain.applyGain (buffer, buffer.getNumSamples());
}

juce::AudioProcessorEditor* DrumAudioProcessor::createEditor() { return new DrumEditor (*this); }

//==============================================================================
Kit DrumAudioProcessor::getKit() const
{
    const juce::ScopedLock guard (kitLock);
    return kit;
}

Shape DrumAudioProcessor::shapeFor (int pad) const
{
    return { parameters.getRawParameterValue ("drumness")->load() / 100.0f,
             parameters.getRawParameterValue (padParameter (pad, "tune"))->load(),
             parameters.getRawParameterValue (padParameter (pad, "length"))->load() };
}

void DrumAudioProcessor::moveTo (int pad)
{
    auto& p = kit.pads[(size_t) pad];
    if (kit.sound == nullptr || ! kit.sound->usable())
        return;
    if (p.customStart >= 0)
    {
        p.moment = SoundAnalyzer::momentAt (*kit.sound, p.customStart);
        return;
    }
    const auto& choices = kit.sound->choices[(size_t) pad];
    p.choice = juce::jlimit (0, (int) choices.size() - 1, p.choice);
    p.moment = kit.sound->moments[(size_t) choices[(size_t) p.choice]];
}

void DrumAudioProcessor::setSample (int pad, SamplePtr sample)
{
    auto& current = kit.pads[(size_t) pad].sample;
    if (current != nullptr) retired.push_back (current);
    current = sample;
    sampler.setSample (pad, std::move (sample));
}

void DrumAudioProcessor::loadFile (const juce::File& file)
{
    int mine = 0;
    {
        const juce::ScopedLock guard (kitLock);
        mine = ++generation;
        kit.status = Kit::Status::loading;
        kit.error = {};
    }
    sendChangeMessage();

    pool.addJob ([this, file, mine]
    {
        {
            const juce::ScopedLock guard (kitLock);
            if (mine != generation) return; // another file was dropped before this one's turn came
        }
        auto read = MediaReader::read (file);
        auto sound = std::make_shared<Sound>();
        if (read.error.isEmpty())
        {
            *sound = SoundAnalyzer::analyse (std::move (read.audio));
            if (! sound->usable()) read.error = "This file is silent";
        }
        if (read.error.isNotEmpty())
        {
            const juce::ScopedLock guard (kitLock);
            if (mine != generation) return;
            kit.error = read.error;
            kit.status = kit.sound != nullptr ? Kit::Status::ready : Kit::Status::empty; // the old kit stays
            sendChangeMessage();
            return;
        }
        const auto packed = pack (sound->audio);
        std::array<SamplePtr, numDrums> samples;
        changed = 0; // (settings changed after this are picked up again)
        for (int i = 0; i < numDrums; ++i)
            samples[(size_t) i] = makeSample (*sound, sound->moments[(size_t) sound->choices[(size_t) i].front()], i, shapeFor (i));

        const juce::ScopedLock guard (kitLock);
        if (mine != generation) return; // another file was dropped in the meantime
        kit.sound = sound;
        kit.name = file.getFileNameWithoutExtension();
        kit.fileSeconds = read.fileSeconds;
        kit.shortened = read.shortened;
        kit.status = Kit::Status::ready;
        packedSound = packed;
        for (int i = 0; i < numDrums; ++i)
        {
            kit.pads[(size_t) i].choice = 0;
            kit.pads[(size_t) i].customStart = -1;
            moveTo (i);
            ++version[(size_t) i];
            setSample (i, samples[(size_t) i]);
        }
        sendChangeMessage();
    });
}

void DrumAudioProcessor::remake (int pads)
{
    const juce::ScopedLock guard (kitLock);
    if (kit.sound == nullptr)
        return;
    for (int i = 0; i < numDrums; ++i)
        if ((pads & (1 << i)) != 0)
        {
            const int mine = ++version[(size_t) i];
            pool.addJob ([this, i, mine]
            {
                std::shared_ptr<const Sound> sound;
                Moment moment;
                {
                    const juce::ScopedLock inner (kitLock);
                    if (mine != version[(size_t) i]) return; // changed again since: a later job makes it
                    sound = kit.sound;
                    moment = kit.pads[(size_t) i].moment;
                }
                auto sample = makeSample (*sound, moment, i, shapeFor (i));
                const juce::ScopedLock inner (kitLock);
                if (mine != version[(size_t) i]) return;
                setSample (i, std::move (sample));
                sendChangeMessage();
            });
        }
}

void DrumAudioProcessor::timerCallback()
{
    if (const int pads = changed.exchange (0); pads != 0)
        remake (pads);

    // Let go of replaced samples once nothing plays them.
    const juce::ScopedLock guard (kitLock);
    retired.erase (std::remove_if (retired.begin(), retired.end(), [] (auto& s) { return s.use_count() == 1; }), retired.end());
}

void DrumAudioProcessor::stepChoice (int pad, int delta)
{
    {
        const juce::ScopedLock guard (kitLock);
        if (kit.sound == nullptr) return;
        auto& p = kit.pads[(size_t) pad];
        const int count = (int) kit.sound->choices[(size_t) pad].size();
        // From a place of the user's own, the arrows go back to the list where it was left.
        if (p.customStart < 0) p.choice = ((p.choice + delta) % count + count) % count;
        p.customStart = -1;
        moveTo (pad);
    }
    remake (1 << pad);
    sendChangeMessage();
}

void DrumAudioProcessor::setMoment (int pad, int sample)
{
    {
        const juce::ScopedLock guard (kitLock);
        if (kit.sound == nullptr) return;
        kit.pads[(size_t) pad].customStart = juce::jlimit (0, (int) kit.sound->audio.size() - 1, sample);
        moveTo (pad);
    }
    remake (1 << pad);
    sendChangeMessage();
}

void DrumAudioProcessor::shuffle()
{
    {
        const juce::ScopedLock guard (kitLock);
        if (kit.sound == nullptr) return;
        auto& random = juce::Random::getSystemRandom();
        for (int i = 0; i < numDrums; ++i)
        {
            auto& p = kit.pads[(size_t) i];
            const int count = (int) kit.sound->choices[(size_t) i].size();
            if (count > 1) p.choice = (p.choice + 1 + random.nextInt (count - 1)) % count; // never the same one
            p.customStart = -1;
            moveTo (i);
        }
    }
    remake ((1 << numDrums) - 1);
    sendChangeMessage();
}

//==============================================================================
juce::String DrumAudioProcessor::padFileName (int pad) const
{
    const auto k = getKit();
    return juce::File::createLegalFileName (k.name.substring (0, 60) + " " + info ((Drum) pad).fileName) + ".wav";
}

juce::File DrumAudioProcessor::writePad (int pad, const juce::File& folder) const
{
    const auto k = getKit();
    const auto& sample = k.pads[(size_t) pad].sample;
    if (sample == nullptr || ! folder.createDirectory())
        return {};
    const auto file = folder.getChildFile (padFileName (pad));
    return MediaReader::writeWav (file, *sample) ? file : juce::File();
}

juce::File DrumAudioProcessor::exportKit (const juce::File& parent) const
{
    // A new folder every time: never writes over an earlier kit.
    const auto folder = parent.getNonexistentChildFile (juce::File::createLegalFileName (getKit().name.substring (0, 60) + " Kit"), {});
    for (int i = 0; i < numDrums; ++i)
        if (writePad (i, folder) == juce::File()) return {};
    return folder;
}

juce::File DrumAudioProcessor::dragFolder()
{
    return juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile (juce::String (ATD_PRODUCT_NAME) + " drags");
}

//==============================================================================
// The project keeps the sound and the finished drums, so it opens straight away, still works when the
// file is gone, and sounds the same after an update that makes drums differently.
void DrumAudioProcessor::getStateInformation (juce::MemoryBlock& data)
{
    juce::ValueTree state ("AnythingToDrum");
    state.setProperty ("format", 1, nullptr);
    state.appendChild (parameters.copyState(), nullptr);
    {
        const juce::ScopedLock guard (kitLock);
        if (kit.sound != nullptr)
        {
            juce::ValueTree k ("kit");
            k.setProperty ("name", kit.name, nullptr);
            k.setProperty ("fileSeconds", kit.fileSeconds, nullptr);
            k.setProperty ("shortened", kit.shortened, nullptr);
            k.setProperty ("sound", juce::var (packedSound), nullptr);
            for (auto& m : kit.sound->moments)
                k.appendChild ({ "moment", { { "start", m.start }, { "length", m.length }, { "next", m.next }, { "level", m.levelDb }, { "centroid", m.centroid },
                                             { "noisiness", m.noisiness }, { "pitch", m.pitch }, { "tonality", m.tonality }, { "attack", m.attack } } }, nullptr);
            for (int i = 0; i < numDrums; ++i)
            {
                const auto& p = kit.pads[(size_t) i];
                juce::StringArray choices;
                for (int c : kit.sound->choices[(size_t) i]) choices.add (juce::String (c));
                juce::ValueTree pad ("pad");
                pad.setProperty ("choices", choices.joinIntoString (" "), nullptr);
                pad.setProperty ("choice", p.choice, nullptr);
                pad.setProperty ("customStart", p.customStart, nullptr);
                if (p.sample != nullptr) pad.setProperty ("sample", juce::var (pack (*p.sample)), nullptr);
                k.appendChild (pad, nullptr);
            }
            state.appendChild (k, nullptr);
        }
    }
    juce::MemoryOutputStream stream (data, false);
    state.writeToStream (stream);
}

void DrumAudioProcessor::setStateInformation (const void* data, int size)
{
    if (data == nullptr || size <= 0)
        return;
    const auto state = juce::ValueTree::readFromData (data, (size_t) size);
    if (! state.hasType ("AnythingToDrum") || (int) state["format"] != 1)
        return;
    if (const auto settings = state.getChildWithName (parameters.state.getType()); settings.isValid())
        parameters.replaceState (settings.createCopy());

    Kit restored;
    const auto k = state.getChildWithName ("kit");
    const auto* packed = k["sound"].getBinaryData();
    auto sound = std::make_shared<Sound>();
    sound->audio = unpack (packed);
    const int length = (int) sound->audio.size();
    if (length > 0)
    {
        for (const auto& c : k)
            if (c.hasType ("moment"))
            {
                Moment m;
                m.start = juce::jlimit (0, length - 1, (int) c["start"]);
                m.length = std::max (1, (int) c["length"]);
                m.next = juce::jlimit (m.start, length, (int) c.getProperty ("next", length));
                m.levelDb = c["level"];
                m.centroid = std::max (20.0f, (float) c["centroid"]);
                m.noisiness = c["noisiness"];
                m.pitch = c["pitch"];
                m.tonality = c["tonality"];
                m.attack = c["attack"];
                sound->moments.push_back (m);
            }
        int pad = 0;
        for (const auto& c : k)
            if (c.hasType ("pad") && pad < numDrums)
            {
                auto& choices = sound->choices[(size_t) pad];
                for (auto& text : juce::StringArray::fromTokens (c["choices"].toString(), " ", {}))
                    if (const int index = text.getIntValue(); juce::isPositiveAndBelow (index, (int) sound->moments.size())) choices.push_back (index);
                if (choices.empty() && sound->usable()) choices.push_back (0);
                auto& p = restored.pads[(size_t) pad++];
                p.choice = c["choice"];
                p.customStart = c["customStart"];
                if (auto audio = unpack (c["sample"].getBinaryData()); ! audio.empty()) p.sample = std::make_shared<const Sample> (std::move (audio));
            }
        if (pad < numDrums || ! sound->usable()) sound.reset(); // damaged: better no kit than half of one
    }
    else
    {
        sound.reset();
    }

    int missing = 0;
    {
        const juce::ScopedLock guard (kitLock);
        ++generation;
        std::array<SamplePtr, numDrums> samples;
        for (int i = 0; i < numDrums; ++i) samples[(size_t) i] = restored.pads[(size_t) i].sample;
        for (int i = 0; i < numDrums; ++i) restored.pads[(size_t) i].sample = kit.pads[(size_t) i].sample; // (replaced below)
        kit = restored;
        kit.sound = sound;
        kit.status = sound != nullptr ? Kit::Status::ready : Kit::Status::empty;
        kit.name = k["name"].toString();
        kit.fileSeconds = k["fileSeconds"];
        kit.shortened = k["shortened"];
        packedSound = sound != nullptr && packed != nullptr ? *packed : juce::MemoryBlock();
        for (int i = 0; i < numDrums; ++i)
        {
            moveTo (i);
            ++version[(size_t) i];
            setSample (i, sound != nullptr ? samples[(size_t) i] : nullptr);
            if (sound != nullptr && samples[(size_t) i] == nullptr) missing |= 1 << i;
        }
        changed = 0; // the settings came with the finished drums, so nothing has to be made again
    }
    if (missing != 0) remake (missing);
    sendChangeMessage();
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new DrumAudioProcessor(); }
