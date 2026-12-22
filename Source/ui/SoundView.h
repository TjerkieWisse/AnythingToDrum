#pragma once

#include "PluginProcessor.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace atd
{
// The big card: where files are dropped, and then the sound itself. On top the whole sound, showing
// which bits of it became drums. Under it, zoomed in, the bit the selected pad is made from: drag it, or
// its ends, to choose exactly which part. Scroll or pinch to zoom.
class SoundView : public juce::Component
{
public:
    void setKit (const Kit& newKit);
    void setSelected (int pad);
    void setHover (bool fileOverIt);
    void setLights (const std::array<float, numDrums>& now, double seconds); // every frame

    std::function<void()> onBrowse;
    // Another part of the sound for the selected pad: `length` samples of it, or 0 for as long as it
    // lasts by itself. It may move at most `snap` samples to land on the start of a hit.
    std::function<void (int start, int length, int snap)> onPick;

    juce::Rectangle<float> zoomArea() const;  // the zoomed part, inside this component
    void zoomBy (double factor, double around = 0.5);

    void paint (juce::Graphics&) override;
    void resized() override { shape.clear(); }
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override { grabbed = Grab::nothing; }
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseMagnify (const juce::MouseEvent&, float scale) override;

private:
    enum class Grab { nothing, whole, start, end, part, place };
    struct Range { double start = 0.0, length = 1.0; }; // samples

    juce::Rectangle<float> wholeArea() const;
    int size() const { return kit.sound != nullptr ? (int) kit.sound->audio.size() : 0; }
    const Moment& moment() const { return kit.pads[(size_t) selected].moment; }
    float xInWhole (double sample) const;
    float xInZoom (double sample) const;
    double sampleInZoom (float x) const;
    Range framed() const;             // what to zoom in on for the selected pad
    void show (Range);
    juce::Path wave (Range, juce::Rectangle<float> area, float gain) const;
    Grab grabAt (juce::Point<float>) const;
    void drawWhole (juce::Graphics&);
    void drawZoom (juce::Graphics&);

    Kit kit;
    int selected = 0;
    bool hover = false;
    double clock = 0.0;
    std::array<float, numDrums> lights {};
    juce::Path shape;                              // of the whole sound
    std::vector<std::pair<float, float>> extremes; // lowest and highest of every 256 samples, to draw quickly

    Range seen, target; // the zoomed view, and where it's gliding to
    bool gliding = false;
    Grab grabbed = Grab::nothing;
    Moment before;      // the pad's part when a drag began
    int sent = -1;      // the start or end last sent while dragging
    bool follow = false; // the pad was moved in the whole sound, so the zoomed view goes there
};
} // namespace atd
