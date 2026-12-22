#pragma once

#include <array>
#include <vector>

namespace atd
{
// Everything is analysed, made and exported at this rate; files are converted to it when they load.
constexpr double workRate = 44100.0;

enum class Drum { kick, snare, clap, closedHat, openHat, tom, perc, crash };
constexpr int numDrums = 8;

struct DrumInfo
{
    const char* name;
    const char* fileName;
    int note;       // General MIDI
    float peakDb;   // how loud its loudest sample is, so the pads sit together as a kit
};

inline const DrumInfo& info (Drum d)
{
    static const DrumInfo table[numDrums] = {
        { "Kick",       "Kick",       36, -1.0f },
        { "Snare",      "Snare",      38, -2.0f },
        { "Clap",       "Clap",       39, -4.0f },
        { "Closed hat", "Closed Hat", 42, -9.0f },
        { "Open hat",   "Open Hat",   46, -9.0f },
        { "Tom",        "Tom",        45, -3.0f },
        { "Perc",       "Perc",       37, -5.0f },
        { "Crash",      "Crash",      49, -7.0f },
    };
    return table[(size_t) d];
}

// A place in the sound that can become a drum, and what it sounds like there.
struct Moment
{
    int start = 0;           // sample where it begins
    int length = 0;          // samples until it has died away or the next one begins
    int next = 0;            // sample where the next one begins, or the sound ends: nothing from there on belongs to it
    float levelDb = -100.0f; // its loudest 10 ms
    float centroid = 1000.0f; // Hz, how bright
    float noisiness = 0.0f;  // 0 = pure tone, 1 = noise
    float pitch = 0.0f;      // Hz; only meaningful when `tonality` is high
    float tonality = 0.0f;   // 0..1, how clearly it has a pitch
    float attack = 0.0f;     // dB it rises above what came just before
};

constexpr int maxChoices = 8;

// A loaded sound: its audio (mono, at workRate), the moments found in it, and for every drum the
// moments that suit it best, the best one first.
struct Sound
{
    std::vector<float> audio;
    std::vector<Moment> moments;
    std::array<std::vector<int>, numDrums> choices; // indices into `moments`

    bool usable() const { return ! moments.empty(); }
};

// An equaliser with three points the user can move: everything below the first, around the second and
// above the third.
struct Tone
{
    struct Point { float hz, db; };
    std::array<Point, 3> points { { { 120.0f, 0.0f }, { 1000.0f, 0.0f }, { 6000.0f, 0.0f } } };
};

// How a drum is made from its moment.
struct Shape
{
    float drumness = 0.6f; // 0 = the sound as it is, 1 = all drum
    float tune = 0.0f;     // semitones
    float length = 1.0f;   // times the length it would have by itself
    Tone tone {};
};
} // namespace atd
