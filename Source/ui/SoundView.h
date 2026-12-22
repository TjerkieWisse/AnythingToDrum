#pragma once

#include "PluginProcessor.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace atd
{
// The big card: where files are dropped, and then the sound itself, showing which bits of it became
// drums. Click or drag in it to choose another place for the selected pad.
class SoundView : public juce::Component
{
public:
    void setKit (const Kit& newKit);
    void setSelected (int pad);
    void setHover (bool fileOverIt);
    void setLights (const std::array<float, numDrums>& now, double seconds); // every frame

    std::function<void()> onBrowse;
    std::function<void (int sample)> onPick; // a place in the sound was clicked or dragged to

    void paint (juce::Graphics&) override;
    void resized() override { shape.clear(); }
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;

private:
    juce::Rectangle<float> waveArea() const;
    float xFor (int sample) const;
    void buildShape();
    void pick (float x);
    bool ready() const { return kit.sound != nullptr; }

    Kit kit;
    int selected = 0;
    bool hover = false;
    double clock = 0.0;
    std::array<float, numDrums> lights {};
    juce::Path shape;
};
} // namespace atd
