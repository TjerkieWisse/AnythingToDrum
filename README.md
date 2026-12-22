# AnythingToDrum

**Turn any sound into a drum kit.**

![AnythingToDrum](docs/screenshot.png)

Drop in anything: a voice memo, a video from your phone, a song, your dog. It finds the bits that hit and makes eight drums out of them: kick, snare, clap, closed and open hi-hat, tom, perc and crash. Play them with MIDI, drag them into your DAW, or export the kit as WAVs.

By FortyVolts. Runs as VST3, Audio Unit (Logic, GarageBand) and as an app, on macOS and Windows.

(AnythingToDrum is the working name. It's one line at the top of `CMakeLists.txt`.)

## Using it

1. Put it on an instrument track and drop a file on the big card, or click the card to browse. It reads WAV, AIFF, FLAC, MP3, OGG, M4A, AAC, CAF, AMR, WMA, and the sound of MP4, MOV, M4V and 3GP videos, as far as your Mac or PC can open them. From files over three minutes it uses the first three.
2. Press **Play beat** to hear the kit in a beat, at your project's tempo. **Shuffle** makes every drum from another bit of the sound.
3. **Character** is the main knob: from *original* (the bits as they were recorded) to *drum* (held strictly to what a real drum sounds like).
4. Click a pad to play and select it. The arrows try the eight bits that suit that drum best. The small knobs tune the selected drum up to two octaves up or down, make it longer or shorter, and set its level.
5. **Zoom in.** Under the whole sound you see the part the selected drum is made from, magnified. Drag it to move it, drag its ends to use more or less of it, down to a millisecond; click anywhere else to go there. Scroll, pinch or use − and + to zoom, double-click to zoom back to the part.
6. **Shape its frequencies.** Next to it: the drum's frequencies in colour, over those of the bit it's made from in grey. Drag the three points to turn its lows, middle and highs up or down; double-click one to put it back.
7. Drag a pad into your DAW or sampler for the WAV, or press **Export kit** for a folder with all eight.

Everything is saved inside the project, the finished drums included: it still works when the original file is gone, and sounds the same after an update.

| Pad | MIDI notes (General MIDI) |
|---|---|
| Kick | C1 (36), 35 |
| Snare | D1 (38), 40 |
| Clap | D#1 (39) |
| Closed hat | F#1 (42), 44 |
| Open hat | A#1 (46); the closed hat cuts it off |
| Tom | A1 (45), and lower or higher on 41, 43, 47, 48, 50 |
| Perc | C#1 (37), 54, 56, 58 and 60 to 81 |
| Crash | C#2 (49), 51, 52, 53, 55, 57, 59 |

## How it works

No AI and nothing to download: it's signal processing, and a kit takes a fraction of a second.

1. **Find the moments** (`Source/core/SoundAnalyzer`). Everything in the sound that starts suddenly is a candidate, pinned to where its attack begins. A sound without clear starts (a hum, wind) gets its loudest places instead. Each is measured: loudness, brightness, noisiness, pitch, attack, length.
2. **Cast them.** Each drum takes the moment that suits it best *within this sound*: a dull recording's brightest bit still becomes the hi-hat. They're spread out, so the kit uses different parts of the sound; the two hats share one, because they're one instrument.
3. **Make the drums** (`Source/core/DrumMaker`). The drum *is* that bit of the sound; there's no synth or sample library behind it:
   - **Body** (kick, snare, tom, perc): it zooms in on the loudest few milliseconds and plays them at the speed (for a kick typically 4 times slower, for a bright sound 30 times or more) that puts the sound's own pitch where the drum lives. Always by whole octaves, so the kit stays in the sound's key. A drum's quick fall in pitch and its decay go on top; the overtones, growl and wobble are the sound's.
   - **Air** (the snare's rattle, clap, hats, crash): the sound sped up or slowed down only until it's as bright as such a drum can be. Something with a clear tone is broken up into tiny grains, so it rattles but keeps its colour.
   - **Fit**: an equaliser corrects only the octaves that are louder or quieter than in real drums of that kind. Within those limits the sound keeps its own balance, and how long a drum rings follows from the sound too. That's what makes every sound give another kit.
   - Highs a recording simply doesn't have (many phones stop at 8 kHz) are filled in with noise that follows its waveform.
   - As Character goes down, all of this is done less, until the bit is as it was recorded.

## Building

CMake 3.22+ and Xcode or Visual Studio 2022. JUCE is downloaded automatically.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
```

The plugins end up in `build/AnythingToDrum_artefacts/Release`. Every push also builds and tests them on GitHub Actions; the Mac and Windows installers are under *Artifacts* of each run. They aren't signed yet, so opening one gives a warning: on Windows click *More info → Run anyway*; on a Mac go to *System Settings → Privacy & Security → Open Anyway*.

### Tests

- `AtdEngineTest tests/media`: the engine on sounds where the right answer is known, and on phone-style clips (`.m4a`, `.mp4`, `.mov`).
- `AtdPluginTest <sound> <folder>` (configure with `-DATD_BUILD_SCREENSHOT=ON`): drives the whole plugin (dropping files, moving pads, saving and reopening, exporting, changing everything while it plays) and saves pictures of the window.
- CI also runs [pluginval](https://github.com/Tracktion/pluginval) and Apple's `auval`.
- `AtdTool` makes a kit or a beat without the plugin: `AtdTool beat dog.wav out.wav`. `tools/score_kits.py` scores kits for tuning: are they drums, the right ones, still traceable to their sound, and as different from kit to kit as real drums are?

## Credits

Built with [JUCE](https://juce.com) (AGPLv3 or a commercial JUCE licence: check its terms before selling this or releasing it closed-source). Fonts: Michroma, Geist and Geist Mono, SIL Open Font License (`Resources/fonts`).
