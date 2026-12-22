#pragma once

#include "engine/PadSampler.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>

namespace atd
{
// One drum: click to play and select it, the arrows try other moments, drag it out for the WAV.
class PadTile : public juce::Component
{
public:
    explicit PadTile (int pad);

    // `choices` is how many moments there are to try; `choice` is -1 for a place the user picked.
    void setDrum (SamplePtr sample, int choice, int choices);
    void setSelected (bool);
    void setLight (float);

    std::function<void()> onPlay, onDragOut;
    std::function<void (int delta)> onStep;

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseEnter (const juce::MouseEvent&) override { over = true; repaint(); }
    void mouseExit (const juce::MouseEvent&) override { over = false; repaint(); }

private:
    juce::Rectangle<float> arrow (bool next) const;

    const int pad;
    SamplePtr sample;
    int choice = 0, choices = 0;
    bool selected = false, over = false, dragging = false, pressedArrow = false;
    float light = 0.0f;
    juce::Path shape; // 0..1 in both directions
};
} // namespace atd
