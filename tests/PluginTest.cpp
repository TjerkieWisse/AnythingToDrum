// Drives the whole plugin the way a DAW and a person would, checks it, and renders the window to PNGs.
// Usage: AtdPluginTest <sound file> <output folder>    (on Linux without a screen: under xvfb-run)

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "media/MediaReader.h"
#include "core/DrumMaker.h"
#include <iostream>

namespace
{
int failures = 0;
void check (bool ok, const juce::String& what)
{
    std::cout << (ok ? "ok      " : "FAILED  ") << what << "\n";
    if (! ok) ++failures;
}

void pump (int ms)
{
    const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) ms;
    while (juce::Time::getMillisecondCounter() < end) juce::MessageManager::getInstance()->runDispatchLoopUntil (5);
}

bool settle (DrumAudioProcessor& p, int timeout = 20000)
{
    const auto start = juce::Time::getMillisecondCounter();
    pump (60);
    while ((p.isBusy() || p.getKit().status == Kit::Status::loading) && juce::Time::getMillisecondCounter() - start < (juce::uint32) timeout) pump (10);
    pump (60);
    return ! p.isBusy();
}

void snap (juce::Component& c, const juce::File& file)
{
    file.deleteFile();
    juce::FileOutputStream out (file);
    juce::PNGImageFormat().writeImageToStream (c.createComponentSnapshot (c.getLocalBounds(), true, 2.0f), out);
}

float loudness (DrumAudioProcessor& p, int note)
{
    juce::AudioBuffer<float> buffer (2, 512);
    juce::MidiBuffer midi;
    if (note > 0) midi.addEvent (juce::MidiMessage::noteOn (10, note, 1.0f), 0);
    float top = 0.0f;
    for (int i = 0; i < 20; ++i)
    {
        p.processBlock (buffer, midi);
        midi.clear();
        top = std::max (top, buffer.getMagnitude (0, 512));
    }
    return top;
}

bool sameKit (const Kit& a, const Kit& b, float tolerance)
{
    for (size_t i = 0; i < a.pads.size(); ++i)
    {
        const auto &x = a.pads[i].sample, &y = b.pads[i].sample;
        if (x == nullptr || y == nullptr || x->size() != y->size() || a.pads[i].moment.start != b.pads[i].moment.start) return false;
        for (size_t k = 0; k < x->size(); ++k)
            if (std::abs ((*x)[k] - (*y)[k]) > tolerance) return false;
    }
    return a.name == b.name;
}

void run (const juce::File& file, const juce::File& out)
{
    out.createDirectory();
    auto p = std::make_unique<DrumAudioProcessor>();
    p->prepareToPlay (48000.0, 512);
    std::unique_ptr<juce::AudioProcessorEditor> editor (p->createEditor());
    pump (50);
    snap (*editor, out.getChildFile ("1-empty.png"));
    check (loudness (*p, 36) < 1.0e-6f, "no kit, no sound");

    auto* target = dynamic_cast<juce::FileDragAndDropTarget*> (editor.get());
    check (target->isInterestedInFileDrag ({ file.getFullPathName() }), "takes the file");
    target->fileDragEnter ({ file.getFullPathName() }, 100, 100);
    pump (60);
    snap (*editor, out.getChildFile ("2-hover.png"));
    const auto dropped = juce::Time::getMillisecondCounterHiRes();
    target->filesDropped ({ file.getFullPathName() }, 100, 100);
    check (settle (*p), "makes a kit");
    std::cout << "        in about " << juce::roundToInt (juce::Time::getMillisecondCounterHiRes() - dropped - 120.0) << " ms\n";
    auto kit = p->getKit();
    check (kit.status == Kit::Status::ready && kit.error.isEmpty(), "ready: " + kit.name + " " + kit.error);
    for (int i = 0; i < atd::numDrums; ++i)
        check (loudness (*p, atd::info ((atd::Drum) i).note) > 0.05f, juce::String (atd::info ((atd::Drum) i).name) + " plays from MIDI");
    pump (400);
    snap (*editor, out.getChildFile ("3-kit.png"));

    const auto mouse = [] (juce::Component& c, juce::Point<float> from, juce::Point<float> to)
    {
        auto source = juce::Desktop::getInstance().getMainMouseSource();
        const auto now = juce::Time::getCurrentTime();
        const auto event = [&] (juce::Point<float> at) { return juce::MouseEvent (source, at, juce::ModifierKeys::leftButtonModifier, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, now, from, now, 1, true); };
        c.mouseDown (event (from));
        for (int i = 1; i <= 8; ++i) c.mouseDrag (event (from + (to - from) * (i / 8.0f)));
        c.mouseUp (event (to));
    };

    // Clicking in the sound moves the selected pad (the kick), and only that one.
    auto* view = dynamic_cast<atd::SoundView*> (editor->getChildComponent (0));
    if (view == nullptr) for (auto* c : editor->getChildren()) if (auto* v = dynamic_cast<atd::SoundView*> (c)) view = v;
    mouse (*view, { (float) view->getWidth() / 2.0f, 88.0f }, { (float) view->getWidth() / 2.0f, 88.0f });
    check (settle (*p), "moves a pad");
    auto moved = p->getKit();
    check (moved.pads[0].customStart >= 0 && moved.pads[0].sample != kit.pads[0].sample, "the kick is made from the new place");
    check (moved.pads[1].sample == kit.pads[1].sample, "the snare is left alone");

    // The zoomed view: dragging the part's ends changes how much of the sound is used, dragging it moves it.
    pump (700);
    const auto zoom = view->zoomArea();
    const auto part = p->getKit().pads[0].moment;
    const auto x = [&] (double share) { return zoom.getX() + zoom.getWidth() * (float) share; }; // (framed: the part is 1/1.6 of the view, from 15%)
    mouse (*view, { x (0.15 + 0.625), zoom.getCentreY() }, { x (0.15 + 0.3125), zoom.getCentreY() });
    settle (*p);
    const auto halved = p->getKit().pads[0];
    check (halved.moment.start == part.start && std::abs (halved.moment.length - part.length / 2) < part.length / 20, "dragging its end uses half of the part (" + juce::String (part.length) + " to " + juce::String (halved.moment.length) + " samples)");
    check (halved.sample != moved.pads[0].sample, "and makes the drum from that");
    mouse (*view, { x (0.3), zoom.getCentreY() }, { x (0.4), zoom.getCentreY() });
    settle (*p);
    const auto shifted = p->getKit().pads[0].moment;
    check (shifted.start > part.start && shifted.length == halved.moment.length, "dragging the part moves it, as long as it was");
    view->zoomBy (0.25);
    pump (500);
    snap (*editor, out.getChildFile ("4-zoomed.png"));

    // The equaliser: pulling its last point up makes the drum brighter.
    atd::ToneView* toneView = nullptr;
    for (auto* c : editor->getChildren()) if (auto* v = dynamic_cast<atd::ToneView*> (c)) toneView = v;
    const auto dull = p->getKit().pads[0].sample;
    mouse (*toneView, toneView->placeOf (2), toneView->placeOf (2) + juce::Point<float> (-20.0f, -40.0f));
    settle (*p);
    check (p->parameters.getRawParameterValue (DrumAudioProcessor::padParameter (0, "high"))->load() > 6.0f && p->getKit().pads[0].sample != dull, "dragging a point of the equaliser remakes the drum");
    check (p->getKit().pads[1].sample == kit.pads[1].sample, "and still just that one");
    pump (200);
    snap (*editor, out.getChildFile ("5-tone.png"));

    // Settings, saving and opening again.
    auto set = [&] (const juce::String& id, float value) { auto* q = p->parameters.getParameter (id); q->setValueNotifyingHost (q->convertTo0to1 (value)); };
    set (DrumAudioProcessor::padParameter (1, "tune"), 5.0f);
    set (DrumAudioProcessor::padParameter (4, "length"), 1.8f);
    settle (*p);
    check (p->getKit().pads[1].sample != moved.pads[1].sample && p->getKit().pads[2].sample == moved.pads[2].sample, "tuning the snare remakes just the snare");
    set ("drumness", 45.0f);
    p->stepChoice (2, 1);
    settle (*p);
    kit = p->getKit();
    juce::MemoryBlock saved;
    p->getStateInformation (saved);
    std::cout << "        saved in " << (int) saved.getSize() / 1024 << " KB\n";
    DrumAudioProcessor second;
    second.prepareToPlay (48000.0, 512);
    const auto opening = juce::Time::getMillisecondCounterHiRes();
    second.setStateInformation (saved.getData(), (int) saved.getSize());
    std::cout << "        opened in " << juce::roundToInt (juce::Time::getMillisecondCounterHiRes() - opening) << " ms\n";
    check (sameKit (kit, second.getKit(), 1.0e-6f), "a reopened project has the same kit, straight away");
    check (loudness (second, 36) > 0.05f, "and plays, before anything else happens");
    settle (second);
    check (sameKit (kit, second.getKit(), 1.0e-6f), "and still the same a moment later");
    check (std::abs (second.parameters.getRawParameterValue ("drumness")->load() - 45.0f) < 0.01f, "with its settings");
    check (second.getKit().pads[0].moment.length == kit.pads[0].moment.length && std::abs (second.getKit().pads[0].speed - kit.pads[0].speed) < 1.0e-9, "and the parts that were chosen");
    second.stepChoice (0, 0);
    check (settle (second) && second.getKit().pads[0].sample != nullptr, "and can be changed");
    for (int cut : { 0, 5, 100, (int) saved.getSize() / 2, (int) saved.getSize() - 10 }) second.setStateInformation (saved.getData(), cut);
    settle (second);
    check (true, "damaged projects don't crash");
    DrumAudioProcessor blank;
    juce::MemoryBlock none;
    blank.getStateInformation (none);
    second.setStateInformation (none.getData(), (int) none.getSize());
    for (int i = 0; i < 20; ++i) loudness (second, 0); // (lets the last kick ring out)
    check (second.getKit().sound == nullptr && loudness (second, 36) < 1.0e-6f, "opening an empty project empties it");

    // Export: eight WAVs in a new folder each time.
    const auto folder = p->exportKit (out), again = p->exportKit (out);
    check (folder.getNumberOfChildFiles (juce::File::findFiles, "*.wav") == atd::numDrums, "exports eight WAVs: " + folder.getFileName());
    check (again != folder && again.isDirectory(), "exporting again doesn't overwrite: " + again.getFileName());

    // A pad dropped back on the window isn't a new sound.
    const auto pad = p->writePad (0, DrumAudioProcessor::dragFolder());
    check (pad.existsAsFile() && ! target->isInterestedInFileDrag ({ pad.getFullPathName() }), "a pad dropped on its own window is ignored");

    // Many files at once: the last one wins. And a bad one leaves the kit alone.
    const auto copy = out.getChildFile ("Another sound" + file.getFileExtension()), bad = out.getChildFile ("Broken.wav");
    file.copyFileTo (copy);
    bad.replaceWithText ("nope");
    for (int i = 0; i < 6; ++i) { p->loadFile (i % 2 == 0 ? copy : file); pump (i * 15); }
    p->loadFile (copy);
    settle (*p);
    check (p->getKit().name == "Another sound", "after dropping many files, the last one is the kit");
    p->loadFile (bad);
    settle (*p);
    check (p->getKit().error.isNotEmpty() && p->getKit().name == "Another sound" && loudness (*p, 38) > 0.05f, "a broken file keeps the old kit: \"" + p->getKit().error + "\"");
    snap (*editor, out.getChildFile ("6-error.png"));
    p->loadFile (file);
    settle (*p);

    p->shuffle();
    settle (*p);
    check (p->getKit().pads[1].choice != 0 || p->getKit().sound->choices[1].size() == 1, "shuffle picks other moments");

    // The demo beat, while everything keeps changing: no crash, no bad numbers, no clipping mess.
    p->setBeat (true);
    juce::AudioBuffer<float> buffer (2, 512);
    juce::MidiBuffer midi;
    float top = 0.0f;
    bool finite = true;
    for (int i = 0; i < 800; ++i)
    {
        p->processBlock (buffer, midi);
        top = std::max (top, buffer.getMagnitude (0, 512));
        finite = finite && std::isfinite (buffer.getRMSLevel (0, 0, 512));
        if (i % 40 == 0) set ("drumness", (float) (i % 100));
        if (i % 90 == 0) p->shuffle();
        if (i % 8 == 0) pump (2);
        if (i == 790) snap (*editor, out.getChildFile ("7-playing.png"));
    }
    p->setBeat (false);
    check (finite && top > 0.2f && top < 1.6f, "plays while it's being changed (peak " + juce::String (juce::Decibels::gainToDecibels (top), 1) + " dB)");

    // Closing in the middle of loading.
    p->loadFile (file);
    editor.reset();
    p.reset();
    check (true, "closes while loading");
}
} // namespace

int main (int argc, char* argv[])
{
    if (argc < 3)
    {
        std::cout << "Usage: AtdPluginTest <sound> <folder>\n";
        return 2;
    }
    const juce::ScopedJuceInitialiser_GUI gui;
    const auto here = juce::File::getCurrentWorkingDirectory();
    // On a Mac, parts of a closed window live on until this pool is emptied, which has to be before JUCE
    // shuts down. (A DAW empties one after every event.)
    JUCE_AUTORELEASEPOOL
    {
        run (here.getChildFile (juce::String::fromUTF8 (argv[1])), here.getChildFile (juce::String::fromUTF8 (argv[2])));
    }
    std::cout << (failures == 0 ? "All plugin checks passed\n" : juce::String (failures) + " checks FAILED\n") << std::flush;
    return failures == 0 ? 0 : 1;
}
