#pragma once

#include "Drums.h"

namespace atd
{
// Turns one moment of a sound into a drum.
//
// All of it is made from the sound itself:
//  - the body (kick, snare, tom, perc) is an oscillator that plays the sound's own waveform, one cycle
//    of it, with a drum's falling pitch and decay;
//  - the texture (the snare's rattle, hats, clap, crash) is the sound itself, sped up or slowed down
//    to where that drum lives, with its loudness per frequency band pulled towards a drum's (where the
//    sound has nothing to turn up, noise that follows its waveform fills the band);
//  - and the sound as it was, cut to a drum's length, is mixed back in as `drumness` goes down.
class DrumMaker
{
public:
    // Mono, at workRate, ready to play or save. The same input always gives the same drum.
    static std::vector<float> make (const Sound& sound, const Moment& moment, Drum drum, Shape shape);
};
} // namespace atd
