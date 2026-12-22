#pragma once

#include "PluginProcessor.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace atd
{
// The frequencies of the selected drum, low to high, over those of the bit of sound it's made from. Three
// points turn up or down its lows, middle and highs: drag one, double-click it to put it back.
class ToneView : public juce::Component
{
public:
    explicit ToneView (juce::AudioProcessorValueTreeState&);

    void setPad (int pad);
    void setDrum (const Kit& kit); // the kit, whenever it changes
    void update();                 // every frame: draws when a point has moved (by automation, too)

    juce::Point<float> placeOf (int point) const; // where a point is, inside this component

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { over = -1; repaint(); }
    void mouseDoubleClick (const juce::MouseEvent&) override;

private:
    juce::Rectangle<float> graph() const { return getLocalBounds().toFloat().withTrimmedBottom (28.0f); }
    float xFor (double hz) const;
    double hzAt (float x) const;
    float yFor (double db) const;
    juce::RangedAudioParameter& parameter (int point, bool frequency) const;
    Tone tone() const;
    int pointAt (juce::Point<float>) const;
    juce::Path outline (const std::vector<float>& audio, int start, int length) const; // its spectrum, as a hill

    juce::AudioProcessorValueTreeState& parameters;
    int pad = 0, over = -1, dragged = -1;
    juce::Point<float> offset; // from the mouse to the point's middle, while dragging
    Tone drawn;
    SamplePtr sample;
    int start = -1, length = 0;
    std::shared_ptr<const Sound> sound;
    juce::Path hill, source;
};
} // namespace atd
