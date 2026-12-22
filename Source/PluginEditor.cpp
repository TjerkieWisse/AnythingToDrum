#include "PluginEditor.h"
#include "media/MediaReader.h"

using namespace atd;

namespace
{
constexpr int margin = 24, top = 76, viewHeight = 286, tilesTop = top + viewHeight + 16, tileHeight = 150, tileGap = 12, sideX = 732, sideWidth = 204;
const juce::Rectangle<int> knobCard { sideX, tilesTop, sideWidth, 184 }, padCard { sideX, tilesTop + 196, sideWidth, 116 };
} // namespace

DrumEditor::DrumEditor (DrumAudioProcessor& p)
    : AudioProcessorEditor (p), processor (p),
      logo (juce::Drawable::createFromImageData (BinaryData::fortyvoltslockup_svg, BinaryData::fortyvoltslockup_svgSize)),
      toneView (p.parameters), volumeAttachment (p.parameters, "volume", volume), drumnessAttachment (p.parameters, "drumness", drumness)
{
    setLookAndFeel (&look);

    addAndMakeVisible (view);
    view.onBrowse = [this] { browse(); };
    view.onPick = [this] (int start, int samples, int snap) { playWhenMade (selected); processor.setMoment (selected, start, samples, snap); };
    addChildComponent (toneView);
    for (auto* b : { &zoomOut, &zoomIn }) addChildComponent (*b);
    zoomOut.setTooltip ("Zoom out");
    zoomIn.setTooltip ("Zoom in");
    zoomOut.onClick = [this] { view.zoomBy (2.0); };
    zoomIn.onClick = [this] { view.zoomBy (0.5); };

    for (int i = 0; i < numDrums; ++i)
    {
        auto tile = std::make_unique<PadTile> (i);
        tile->onPlay = [this, i] { select (i); processor.play (i); };
        tile->onStep = [this, i] (int delta) { select (i); playWhenMade (i); processor.stepChoice (i, delta); };
        tile->onDragOut = [this, i] { dragOut (i); };
        addAndMakeVisible (*tile);
        tiles.push_back (std::move (tile));
    }

    for (auto* b : { &beatButton, &shuffleButton, &loadButton, &exportButton }) addAndMakeVisible (*b);
    exportButton.getProperties().set ("primary", true);
    beatButton.setTooltip ("Hear the kit in a beat, at your project's tempo");
    shuffleButton.setTooltip ("Make every drum from another bit of the sound");
    beatButton.onClick = [this] { processor.setBeat (! processor.isBeatOn()); refresh(); };
    shuffleButton.onClick = [this] { processor.shuffle(); };
    loadButton.onClick = [this] { browse(); };
    exportButton.onClick = [this] { exportKit(); };

    for (juce::Component* c : std::initializer_list<juce::Component*> { &volume, &drumness, &tune, &length, &level }) addAndMakeVisible (*c);
    volume.setTitle ("Volume");
    volume.setTooltip ("Volume");
    drumness.setTitle ("Original to drum");
    drumness.setTooltip ("How far the sound is turned into a drum. Lower keeps more of the original.");
    for (auto [slider, id] : { std::pair<juce::Slider*, const char*> { &volume, "volume" }, { &drumness, "drumness" } })
        if (auto* parameter = processor.parameters.getParameter (id))
            slider->setDoubleClickReturnValue (true, parameter->convertFrom0to1 (parameter->getDefaultValue()));

    select (0);
    processor.addChangeListener (this);
    setSize (960, tilesTop + 2 * tileHeight + tileGap + margin);
    refresh();
    lastFrame = juce::Time::getMillisecondCounterHiRes();
    startTimerHz (60);
}

DrumEditor::~DrumEditor()
{
    processor.removeChangeListener (this);
    setLookAndFeel (nullptr);
}

void DrumEditor::paint (juce::Graphics& g)
{
    g.fillAll (theme::ground);
    theme::drawCard (g, view.getBounds().toFloat(), theme::cardRadius, true);
    theme::drawCard (g, knobCard.toFloat(), theme::tileRadius, false);
    theme::drawCard (g, padCard.toFloat(), theme::tileRadius, false);

    if (logo != nullptr)
        logo->drawWithin (g, { 28.0f, 30.0f, 158.0f, 20.0f }, juce::RectanglePlacement::xLeft | juce::RectanglePlacement::yMid, 1.0f);
    g.setColour (juce::Colour (0xffd4d4d4));
    g.fillRect (204.0f, 29.0f, 1.0f, 22.0f);
    g.setColour (theme::ink);
    g.setFont (theme::wide (11.5f));
    g.drawText (juce::String (ATD_PRODUCT_NAME).toUpperCase(), juce::Rectangle<float> (221.0f, 30.0f, 260.0f, 20.0f), juce::Justification::centredLeft);

    g.setColour (theme::grey);
    g.setFont (theme::mono (10.5f));
    g.drawText ("volume", juce::Rectangle<float> (530.0f, 32.0f, 58.0f, 16.0f), juce::Justification::centredRight);

    // Around the big knob: what its two ends mean.
    g.setColour (theme::ink);
    const auto k = knobCard.toFloat();
    g.setFont (theme::text (13.5f));
    g.drawText ("Character", k.withTrimmedLeft (16.0f).withY (k.getY() + 11.0f).withHeight (18.0f), juce::Justification::centredLeft);
    g.setColour (theme::grey);
    g.setFont (theme::mono (10.5f));
    const auto ends = k.reduced (24.0f, 0.0f).withY (k.getBottom() - 28.0f).withHeight (16.0f);
    g.drawText ("original", ends, juce::Justification::centredLeft);
    g.drawText ("drum", ends, juce::Justification::centredRight);

    g.setColour (theme::ink);
    g.setFont (theme::text (13.5f));
    const auto c = padCard.toFloat();
    g.drawText (info ((Drum) selected).name, c.withTrimmedLeft (16.0f).withY (c.getY() + 11.0f).withHeight (18.0f), juce::Justification::centredLeft);
}

void DrumEditor::resized()
{
    view.setBounds (margin, top, 912, viewHeight);
    exportButton.setBounds (820, 22, 116, 36);
    loadButton.setBounds (736, 22, 76, 36);
    volume.setBounds (596, 30, 124, 20);
    shuffleButton.setBounds (view.getRight() - 24 - 78, top + 18, 78, 32);
    beatButton.setBounds (shuffleButton.getX() - 8 - 92, top + 18, 92, 32);

    const auto zoom = view.zoomArea().toNearestInt().translated (view.getX(), view.getY());
    toneView.setBounds (zoom.getRight() + 20, zoom.getY(), view.getRight() - 24 - zoom.getRight() - 20, zoom.getHeight() + 28);
    zoomIn.setBounds (zoom.getRight() - 24, zoom.getBottom() + 5, 24, 24);
    zoomOut.setBounds (zoomIn.getX() - 28, zoomIn.getY(), 24, 24);

    constexpr int width = 165, height = tileHeight, gap = tileGap;
    for (int i = 0; i < (int) tiles.size(); ++i)
        tiles[(size_t) i]->setBounds (margin + (i % 4) * (width + gap), tilesTop + (i / 4) * (height + gap), width, height);

    drumness.setBounds (knobCard.getCentreX() - 58, knobCard.getY() + 36, 116, 116);
    for (int i = 0; i < 3; ++i)
        std::array<juce::Component*, 3> { &tune, &length, &level }[(size_t) i]->setBounds (padCard.getX() + 6 + i * 64, padCard.getY() + 36, 64, 70);
}

//==============================================================================
void DrumEditor::select (int pad)
{
    selected = pad;
    for (int i = 0; i < (int) tiles.size(); ++i) tiles[(size_t) i]->setSelected (i == pad);
    view.setSelected (pad);
    toneView.setPad (pad);
    toneView.setDrum (processor.getKit());

    // The three small knobs now belong to this pad. (Old attachments go first: they'd copy values.)
    tuneAttachment.reset();
    lengthAttachment.reset();
    levelAttachment.reset();
    const auto attach = [&] (juce::Slider& s, const char* what)
    {
        const auto id = DrumAudioProcessor::padParameter (pad, what);
        auto attachment = std::make_unique<Attachment> (processor.parameters, id, s);
        if (auto* parameter = processor.parameters.getParameter (id))
            s.setDoubleClickReturnValue (true, parameter->convertFrom0to1 (parameter->getDefaultValue()));
        return attachment;
    };
    tuneAttachment = attach (tune, "tune");
    lengthAttachment = attach (length, "length");
    levelAttachment = attach (level, "level");
    repaint (padCard);
}

void DrumEditor::refresh()
{
    const auto kit = processor.getKit();
    const bool ready = kit.sound != nullptr;
    view.setKit (kit);
    toneView.setDrum (kit);
    for (int i = 0; i < numDrums; ++i)
    {
        const auto& p = kit.pads[(size_t) i];
        tiles[(size_t) i]->setDrum (p.sample, p.customStart >= 0 ? -1 : p.choice, ready ? (int) kit.sound->choices[(size_t) i].size() : 0);
    }
    for (juce::Component* c : std::initializer_list<juce::Component*> { &beatButton, &shuffleButton, &toneView, &zoomOut, &zoomIn }) c->setVisible (ready);
    exportButton.setEnabled (ready);
    beatButton.setToggleState (processor.isBeatOn(), juce::dontSendNotification);
    beatButton.setButtonText (processor.isBeatOn() ? "Stop" : "Play beat");

    if (waitingPad >= 0 && kit.pads[(size_t) waitingPad].sample != waitingToReplace)
    {
        if (! processor.isBeatOn()) processor.play (waitingPad);
        waitingPad = -1;
        waitingToReplace = nullptr;
    }
}

void DrumEditor::playWhenMade (int pad)
{
    waitingPad = pad;
    waitingToReplace = processor.getKit().pads[(size_t) pad].sample;
}

void DrumEditor::timerCallback()
{
    const double now = juce::Time::getMillisecondCounterHiRes();
    const double seconds = juce::jlimit (0.0, 0.1, (now - lastFrame) / 1000.0);
    lastFrame = now;
    std::array<float, numDrums> lights {};
    for (int i = 0; i < numDrums; ++i)
    {
        lights[(size_t) i] = processor.activity (i);
        tiles[(size_t) i]->setLight (lights[(size_t) i]);
    }
    view.setLights (lights, seconds);
    if (toneView.isVisible()) toneView.update();
    processor.fadeActivity ((float) std::exp (-seconds * 6.0));
}

//==============================================================================
bool DrumEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    // Not our own pads: a quick tap can turn into a drag that ends here, and shouldn't replace the kit.
    for (auto& f : files)
        if (const juce::File file (f); MediaReader::canRead (file) && ! file.isAChildOf (DrumAudioProcessor::dragFolder()))
            return true;
    return false;
}

void DrumEditor::filesDropped (const juce::StringArray& files, int, int)
{
    view.setHover (false);
    for (auto& f : files)
        if (isInterestedInFileDrag ({ f }))
        {
            processor.loadFile (juce::File (f));
            return;
        }
}

void DrumEditor::browse()
{
    chooser = std::make_unique<juce::FileChooser> ("Pick any sound or video", juce::File(), MediaReader::wildcard());
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& c)
    {
        if (const auto file = c.getResult(); file.existsAsFile()) processor.loadFile (file);
    });
}

void DrumEditor::exportKit()
{
    chooser = std::make_unique<juce::FileChooser> ("Where should the kit go?", juce::File::getSpecialLocation (juce::File::userMusicDirectory));
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [this] (const juce::FileChooser& c)
    {
        if (c.getResult() == juce::File()) return;
        const auto folder = processor.exportKit (c.getResult());
        if (folder != juce::File()) folder.revealToUser();
        else juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, ATD_PRODUCT_NAME, "The kit couldn't be saved there. Try another folder.");
    });
}

void DrumEditor::dragOut (int pad)
{
    const auto file = processor.writePad (pad, DrumAudioProcessor::dragFolder());
    if (file.existsAsFile()) juce::DragAndDropContainer::performExternalDragDropOfFiles ({ file.getFullPathName() }, false, this);
}
