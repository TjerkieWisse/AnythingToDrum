#pragma once

#include "Drums.h"

namespace atd
{
// Finds the moments in any sound (hits, syllables, barks... or, in a sound without any, places spread
// over it) and decides which suit which drum.
class SoundAnalyzer
{
public:
    // `audio` is mono at workRate. The result has no moments when the sound is silent.
    static Sound analyse (std::vector<float> audio);

    // Describes the moment at a place the user points at. It snaps to a moment that was found when
    // that is at most `snap` samples away, so it's easy to land on the start of a hit. It lasts until it
    // has died away or the next hit, or for exactly `length` samples when that's more than 0.
    static Moment momentAt (const Sound& sound, int sample, int length = 0, int snap = (int) (0.02 * workRate));
};
} // namespace atd
