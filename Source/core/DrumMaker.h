#pragma once

#include "Drums.h"
#include "Dsp.h"

namespace atd
{
// Turns one moment of a sound into a drum, the way drums are made from found sounds.
//
//  - You hear the recording itself, played straight through once at one speed, with its own attack and fade:
//    no loops, no grains, no falling pitch. Only as slow or fast as still sounds real (see `ways` in the .cpp).
//  - What it hits rings along: a skin, a cymbal's metal, a snare's wires. Their tuning, length and overtones
//    follow from the recording, and they only add what it doesn't have itself.
//  - An equaliser corrects what no real drum of that kind has (see `usual`), and a small room surrounds it.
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
