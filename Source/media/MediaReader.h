#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <functional>
#include <vector>

namespace atd
{
// Reads the sound of any file a phone or computer is likely to have: audio files, voice memos (.m4a)
// and videos (.mp4, .mov). Common audio formats are read by JUCE, the rest by the operating system's
// own decoders: AVFoundation on macOS, Media Foundation on Windows (and ffmpeg, if installed, on Linux).
class MediaReader
{
public:
    static constexpr double maxSeconds = 180.0;

    struct Result
    {
        std::vector<float> audio; // mono, at workRate
        double fileSeconds = 0.0;
        bool shortened = false;   // the file is longer than maxSeconds: only its start was read
        juce::String error;       // empty when it worked
    };

    static Result read (const juce::File& file);

    static bool canRead (const juce::File& file); // by its extension
    static juce::String wildcard();               // for file choosers

    // 24-bit mono WAV at workRate.
    static bool writeWav (const juce::File& file, const std::vector<float>& audio);
};

namespace detail
{
// Interleaved audio of the file's first `maxSeconds` as the system decodes it. Returns an error
// message for the user, or an empty string.
struct Decoded
{
    std::vector<float> samples;
    int channels = 0;
    double rate = 0.0, fileSeconds = 0.0;
};
juce::String decodeWithSystem (const juce::File& file, double maxSeconds, Decoded& result);
} // namespace detail
} // namespace atd
