#include "MediaReader.h"
#include "core/Drums.h"
#include "core/Dsp.h"

namespace atd
{
namespace
{
const juce::StringArray& extensions()
{
    static const juce::StringArray list { "wav", "aif", "aiff", "flac", "mp3", "ogg",
                                          "m4a", "aac", "caf", "amr", "wma",
                                          "mp4", "mov", "m4v", "3gp" };
    return list;
}

// One channel. Averages them, unless they cancel each other out (a phone clip with one side inverted).
std::vector<float> toMono (const std::vector<float>& samples, int channels)
{
    const size_t frames = samples.size() / (size_t) std::max (1, channels);
    std::vector<float> mono (frames, 0.0f), first (frames, 0.0f);
    for (size_t i = 0; i < frames; ++i)
    {
        float sum = 0.0f;
        for (int c = 0; c < channels; ++c)
        {
            // Broken files can hold values that aren't numbers.
            const float v = samples[i * (size_t) channels + (size_t) c];
            const float safe = std::isfinite (v) ? juce::jlimit (-8.0f, 8.0f, v) : 0.0f;
            sum += safe;
            if (c == 0) first[i] = safe;
        }
        mono[i] = sum / (float) channels;
    }
    const auto level = [] (const std::vector<float>& x) { return dsp::rms (x.data(), (int) x.size()); };
    return level (mono) < 0.1 * level (first) ? first : mono;
}

bool decodeWithJuce (const juce::File& file, double maxSeconds, detail::Decoded& d)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr || reader->sampleRate <= 0.0 || reader->numChannels == 0 || reader->lengthInSamples <= 0)
        return false;
    d.rate = reader->sampleRate;
    d.channels = (int) std::min (2u, reader->numChannels);
    d.fileSeconds = (double) reader->lengthInSamples / d.rate;
    const int frames = (int) std::min ((double) reader->lengthInSamples, maxSeconds * d.rate);
    juce::AudioBuffer<float> buffer (d.channels, frames);
    if (! reader->read (&buffer, 0, frames, 0, true, d.channels > 1))
        return false;
    d.samples.resize ((size_t) frames * (size_t) d.channels);
    for (int c = 0; c < d.channels; ++c)
        for (int i = 0; i < frames; ++i)
            d.samples[(size_t) i * (size_t) d.channels + (size_t) c] = buffer.getSample (c, i);
    return true;
}
} // namespace

MediaReader::Result MediaReader::read (const juce::File& file)
{
    Result r;
    if (! file.existsAsFile())
    {
        r.error = "This file isn't there any more";
        return r;
    }
    detail::Decoded d;
    if (! decodeWithJuce (file, maxSeconds, d))
    {
        d = {};
        r.error = detail::decodeWithSystem (file, maxSeconds, d);
        if (r.error.isNotEmpty())
            return r;
    }
    if (d.samples.empty() || d.channels < 1 || d.rate < 1000.0)
    {
        r.error = "There's no sound in this file";
        return r;
    }
    auto mono = toMono (d.samples, d.channels);
    r.fileSeconds = std::max (d.fileSeconds, (double) mono.size() / d.rate);
    r.shortened = r.fileSeconds > maxSeconds + 0.5;
    r.audio = std::abs (d.rate - workRate) < 0.5 ? std::move (mono)
                                                 : dsp::readResampled (mono, 0.0, d.rate / workRate, (int) ((double) mono.size() * workRate / d.rate));
    return r;
}

bool MediaReader::canRead (const juce::File& file)
{
    return file.existsAsFile() && extensions().contains (file.getFileExtension().trimCharactersAtStart ("."), true);
}

juce::String MediaReader::wildcard()
{
    juce::StringArray patterns;
    for (auto& e : extensions())
    {
        patterns.add ("*." + e);
       #if JUCE_LINUX
        patterns.add ("*." + e.toUpperCase()); // phones write IMG_1234.MOV
       #endif
    }
    return patterns.joinIntoString (";");
}

bool MediaReader::writeWav (const juce::File& file, const std::vector<float>& audio)
{
    file.deleteFile();
    auto stream = file.createOutputStream();
    if (stream == nullptr)
        return false;
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (stream.get(), workRate, 1, 24, {}, 0));
    if (writer == nullptr)
        return false;
    stream.release(); // the writer owns it now
    const float* channels[] = { audio.data() };
    return writer->writeFromFloatArrays (channels, 1, (int) audio.size());
}

#if ! JUCE_MAC && ! JUCE_WINDOWS
// Linux has no decoder of its own: use ffmpeg when it's there.
juce::String detail::decodeWithSystem (const juce::File& file, double maxSeconds, Decoded& d)
{
    const juce::TemporaryFile raw (".f32");
    juce::ChildProcess ffmpeg;
    if (! ffmpeg.start (juce::StringArray { "ffmpeg", "-v", "error", "-y", "-t", juce::String (maxSeconds + 1.0), "-i", file.getFullPathName(),
                                            "-vn", "-ac", "2", "-ar", "44100", "-f", "f32le", raw.getFile().getFullPathName() }))
        return "Install ffmpeg to open this kind of file";
    ffmpeg.waitForProcessToFinish (120000);
    juce::MemoryBlock data;
    if (ffmpeg.getExitCode() != 0 || ! raw.getFile().loadFileAsData (data) || data.getSize() < 8)
        return "Can't find any sound in this file";
    d.channels = 2;
    d.rate = 44100.0;
    d.samples.resize (data.getSize() / sizeof (float));
    std::memcpy (d.samples.data(), data.getData(), d.samples.size() * sizeof (float));
    d.fileSeconds = (double) d.samples.size() / 2.0 / d.rate;
    return {};
}
#endif
} // namespace atd
