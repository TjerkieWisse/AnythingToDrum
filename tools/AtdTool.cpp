// Makes a kit from a file without the plugin, for listening and measuring.
// Usage: AtdTool kit <sound> <output-folder> [drumness 0..1]     every drum's best choice as WAVs
//        AtdTool beat <sound> <file.wav> [drumness] [bpm]        the start of the sound, then the kit in the demo beat
//        AtdTool moments <sound>                                 what was found in the sound

#include "core/DrumMaker.h"
#include "core/SoundAnalyzer.h"
#include "engine/PadSampler.h"
#include "media/MediaReader.h"
#include <iostream>

int main (int argc, char* argv[])
{
    const juce::StringArray args (argv + 1, argc - 1);
    if (args.size() < 2)
    {
        std::cerr << "Usage: AtdTool kit <sound> <folder> [drumness] | AtdTool moments <sound>\n";
        return 2;
    }
    const auto here = juce::File::getCurrentWorkingDirectory();
    auto loaded = atd::MediaReader::read (here.getChildFile (args[1]));
    if (loaded.error.isNotEmpty())
    {
        std::cerr << loaded.error << "\n";
        return 1;
    }
    const auto before = juce::Time::getMillisecondCounterHiRes();
    const auto sound = atd::SoundAnalyzer::analyse (loaded.audio);
    const auto analysed = juce::Time::getMillisecondCounterHiRes();
    if (args[0] == "moments")
    {
        for (auto& m : sound.moments)
            std::cout << juce::String (m.start / atd::workRate, 3) << " s  length " << juce::String (m.length / atd::workRate, 3) << "  level "
                      << juce::String (m.levelDb, 1) << "  centroid " << juce::roundToInt (m.centroid) << "  noisy " << juce::String (m.noisiness, 2)
                      << "  pitch " << juce::String (m.pitch, 1) << " (" << juce::String (m.tonality, 2) << ")  attack " << juce::String (m.attack, 1) << "\n";
        return sound.usable() ? 0 : 1;
    }
    if (! sound.usable()) { std::cerr << "Nothing to hear in this file\n"; return 1; }

    if (args.size() < 3) { std::cerr << "Where should it go?\n"; return 2; }
    if (args[0] == "beat")
    {
        atd::PadSampler sampler;
        sampler.prepare (atd::workRate);
        for (int d = 0; d < atd::numDrums; ++d)
        {
            const auto& m = sound.moments[(size_t) sound.choices[(size_t) d].front()];
            sampler.setLevel (d, 0.63f);
            sampler.setSample (d, std::make_shared<const atd::Sample> (atd::DrumMaker::make (sound, m, (atd::Drum) d, { args.size() > 3 ? args[3].getFloatValue() : 0.6f, 0.0f, 1.0f })));
        }
        const double bpm = args.size() > 4 ? args[4].getDoubleValue() : 100.0;
        const int bars = (int) (atd::workRate * 60.0 / bpm * 16.0), lead = std::min ((int) sound.audio.size(), (int) (2.5 * atd::workRate));
        juce::AudioBuffer<float> beat (1, bars);
        beat.clear();
        sampler.setBeat (true);
        sampler.render (beat, {}, bpm);
        // From just before the first thing that can be heard.
        const int from = std::max (0, sound.moments.front().start - 2000);
        std::vector<float> all ((size_t) lead, 0.0f);
        for (int i = 0; i < lead && from + i < (int) sound.audio.size(); ++i)
            all[(size_t) i] = 0.7f * sound.audio[(size_t) (from + i)] * std::min (1.0f, (float) (lead - i) / 4000.0f);
        all.insert (all.end(), (size_t) (0.3 * atd::workRate), 0.0f);
        for (int i = 0; i < bars; ++i) all.push_back (juce::jlimit (-1.0f, 1.0f, beat.getSample (0, i)));
        return atd::MediaReader::writeWav (here.getChildFile (args[2]), all) ? 0 : 1;
    }

    const auto folder = here.getChildFile (args[2]);
    folder.createDirectory();
    atd::Shape shape;
    if (args.size() > 3) shape.drumness = args[3].getFloatValue();
    for (int d = 0; d < atd::numDrums; ++d)
    {
        const auto& m = sound.moments[(size_t) sound.choices[(size_t) d].front()];
        const auto audio = atd::DrumMaker::make (sound, m, (atd::Drum) d, shape);
        if (! atd::MediaReader::writeWav (folder.getChildFile (juce::String (atd::info ((atd::Drum) d).fileName) + ".wav"), audio)) return 1;
        std::cout << atd::info ((atd::Drum) d).name << ": " << m.length / 44 << " ms of it from " << juce::String (m.start / atd::workRate, 3) << " s, at " << juce::String (atd::DrumMaker::speed (sound, m, (atd::Drum) d, shape), 3) << "x speed\n";
    }
    std::cout << sound.moments.size() << " moments; analysed in " << juce::roundToInt (analysed - before) << " ms, kit made in "
              << juce::roundToInt (juce::Time::getMillisecondCounterHiRes() - analysed) << " ms\n";
    return 0;
}
