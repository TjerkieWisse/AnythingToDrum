#pragma once

#include "Theme.h"

namespace atd
{
// Pill buttons, arc knobs and the slim volume slider.
class Look : public juce::LookAndFeel_V4
{
public:
    Look();
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool, bool) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool, bool) override;
    void drawRotarySlider (juce::Graphics&, int, int, int, int, float, float, float, juce::Slider&) override;
    void drawLinearSlider (juce::Graphics&, int, int, int, int, float, float, float, juce::Slider::SliderStyle, juce::Slider&) override;
    int getSliderThumbRadius (juce::Slider&) override { return 7; }
};

// A knob: drag up or down, double-click for the default. Properties: "caption" (under a small knob),
// "centre" (true: the arc starts at the middle, for settings that go both ways).
class Knob : public juce::Slider
{
public:
    explicit Knob (const juce::String& caption = {}, bool fromCentre = false);
};
} // namespace atd
