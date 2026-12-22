#pragma once

#include "Drums.h"
#include "Dsp.h"

namespace atd
{
// Turns one moment of a sound into a drum. The drum *is* that bit of the sound. Nothing is synthesised, except
// highs the recording doesn't have at all: noise that follows its waveform.
//
//  - The body (kick, snare, tom, perc) zooms in on its loudest few milliseconds: they're played at the speed
//    (for a kick typically 4 times slower, sometimes 30) that puts the sound's own pitch where the drum
//    lives, by whole octaves, with a drum's quick fall in pitch. All that's inside the sound, its
//    overtones, growl and wobble, comes along.
//  - The air (the snare's rattle, clap, hats, crash) is the sound sped up or slowed down only as far as it
//    takes to be as bright as such a drum can be; something with a clear tone is broken up into grains.
//  - An equaliser then corrects only what no real drum of that kind has (see `usual` in the .cpp): between
//    those limits the sound keeps its own colour. How long it rings follows from the sound too.
class DrumMaker
{
public:
    // Mono, at workRate, ready to play or save. The same input always gives the same drum.
    static std::vector<float> make (const Sound& sound, const Moment& moment, Drum drum, Shape shape);

    // How much faster (over 1) or slower than recorded the sound is played in this drum.
    static double speed (const Sound& sound, const Moment& moment, Drum drum, Shape shape);

    // The user's equaliser, for making the drum and for drawing its curve.
    static std::array<dsp::Filter, 3> filters (const Tone& tone);
};
} // namespace atd
