#pragma once

#include "PluginProcessor.h"
#include "ui/Look.h"
#include "ui/PadTile.h"
#include "ui/SoundView.h"
#include "ui/ToneView.h"

class DrumEditor : public juce::AudioProcessorEditor,
                   public juce::FileDragAndDropTarget,
                   private juce::ChangeListener,
                   private juce::Timer
{
public:
    explicit DrumEditor (DrumAudioProcessor&);
    ~DrumEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragEnter (const juce::StringArray&, int, int) override { view.setHover (true); }
    void fileDragExit (const juce::StringArray&) override { view.setHover (false); }
    void filesDropped (const juce::StringArray&, int, int) override;

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override { refresh(); }
    void timerCallback() override;
    void refresh();
    void select (int pad);
    void playWhenMade (int pad); // plays the pad as soon as its new version is there
    void browse();
    void exportKit();
    void dragOut (int pad);

    DrumAudioProcessor& processor;
    atd::Look look;
    std::unique_ptr<juce::Drawable> logo;

    atd::SoundView view;
    atd::ToneView toneView;
    juce::TextButton zoomOut { "-" }, zoomIn { "+" };
    std::vector<std::unique_ptr<atd::PadTile>> tiles;
    juce::TextButton beatButton { "Play beat" }, shuffleButton { "Shuffle" }, loadButton { "Load" }, exportButton { "Export kit" };
    juce::Slider volume { juce::Slider::LinearHorizontal, juce::Slider::NoTextBox };
    atd::Knob drumness;
    atd::Knob tune { "tune", true }, length { "length" }, level { "level" };
    using Attachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    Attachment volumeAttachment, drumnessAttachment;
    std::unique_ptr<Attachment> tuneAttachment, lengthAttachment, levelAttachment;

    int selected = 0;
    int waitingPad = -1;            // to play once it's made
    atd::SamplePtr waitingToReplace;
    double lastFrame = 0.0;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::TooltipWindow tooltips { this, 900 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DrumEditor)
};
