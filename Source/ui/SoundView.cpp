#include "SoundView.h"
#include "Theme.h"

namespace atd
{
namespace
{
juce::String clockText (double seconds)
{
    const int s = juce::roundToInt (seconds);
    return juce::String (s / 60) + ":" + juce::String (s % 60).paddedLeft ('0', 2);
}
} // namespace

juce::Rectangle<float> SoundView::waveArea() const { return getLocalBounds().toFloat().reduced (24.0f, 0.0f).withTrimmedTop (84.0f).withTrimmedBottom (24.0f); }

float SoundView::xFor (int sample) const
{
    const auto r = waveArea();
    return r.getX() + r.getWidth() * (float) sample / (float) std::max<size_t> (1, kit.sound->audio.size());
}

void SoundView::setKit (const Kit& newKit)
{
    const bool other = newKit.sound != kit.sound;
    kit = newKit;
    if (other) shape.clear();
    setMouseCursor (kit.sound != nullptr ? juce::MouseCursor::NormalCursor : juce::MouseCursor::PointingHandCursor);
    repaint();
}

void SoundView::setSelected (int pad) { selected = pad; repaint(); }
void SoundView::setHover (bool over) { if (hover != over) { hover = over; repaint(); } }

void SoundView::setLights (const std::array<float, numDrums>& now, double seconds)
{
    // Only draws when something moves: a pad is playing, or a file is being worked on.
    bool moving = kit.status == Kit::Status::loading || hover;
    for (size_t i = 0; i < now.size(); ++i) moving = moving || now[i] > 0.01f || lights[i] > 0.01f;
    lights = now;
    if (! moving) return;
    clock += seconds;
    repaint();
}

void SoundView::buildShape()
{
    const auto r = waveArea();
    const auto& audio = kit.sound->audio;
    const int points = std::max (2, (int) r.getWidth()), n = (int) audio.size();
    std::vector<std::pair<float, float>> range ((size_t) points);
    for (int p = 0; p < points; ++p)
    {
        const int from = (int) ((juce::int64) p * n / points), to = std::max (from + 1, (int) ((juce::int64) (p + 1) * n / points));
        float lo = 0.0f, hi = 0.0f;
        for (int i = from; i < std::min (n, to); ++i) { lo = std::min (lo, audio[(size_t) i]); hi = std::max (hi, audio[(size_t) i]); }
        range[(size_t) p] = { lo, hi };
    }
    const float half = r.getHeight() / 2.0f, thin = 0.7f; // silence is still a line
    shape.startNewSubPath (r.getX(), r.getCentreY());
    for (int p = 0; p < points; ++p) shape.lineTo (r.getX() + (float) p, r.getCentreY() - std::max (thin, range[(size_t) p].second * half));
    for (int p = points - 1; p >= 0; --p) shape.lineTo (r.getX() + (float) p, r.getCentreY() + std::max (thin, -range[(size_t) p].first * half));
    shape.closeSubPath();
}

void SoundView::paint (juce::Graphics& g)
{
    const auto all = getLocalBounds().toFloat();
    if (hover)
    {
        g.setGradientFill (theme::flowGradient (all, -clock, 3.0));
        g.drawRoundedRectangle (all.reduced (1.0f), theme::cardRadius, 2.0f);
    }

    const bool loading = kit.status == Kit::Status::loading;
    if (! ready())
    {
        // Empty: what goes in here.
        const auto middle = all.getCentre();
        g.setColour (theme::ink);
        g.setFont (theme::light (30.0f));
        g.drawText (loading ? "Listening..." : hover ? "Let go to make a kit" : "Drop any sound here", all.withHeight (40.0f).withCentre ({ middle.x, middle.y - 16.0f }), juce::Justification::centred);
        g.setColour (kit.error.isNotEmpty() && ! loading ? theme::warning : theme::grey);
        g.setFont (theme::mono (12.0f));
        g.drawText (loading ? juce::String ("finding the bits that hit") : kit.error.isNotEmpty() ? kit.error + theme::dot() + "click to pick another file"
                                                                                                 : "a voice memo, a video, a song, your dog" + theme::dot() + "or click to browse",
                    all.withHeight (20.0f).withCentre ({ middle.x, middle.y + 22.0f }), juce::Justification::centred);
        if (loading)
        {
            const auto bar = juce::Rectangle<float> (180.0f, 3.0f).withCentre ({ middle.x, middle.y + 50.0f });
            g.setGradientFill (theme::flowGradient (bar, -clock * 3.0, 2.0));
            g.fillRoundedRectangle (bar, 1.5f);
        }
        return;
    }

    // Name, and what clicking does.
    g.setColour (theme::ink);
    g.setFont (theme::text (15.0f));
    g.drawText (kit.name, juce::Rectangle<float> (24.0f, 18.0f, 460.0f, 20.0f), juce::Justification::centredLeft);
    g.setFont (theme::mono (11.0f));
    g.setColour (kit.error.isNotEmpty() ? theme::warning : theme::grey);
    const auto length = kit.shortened ? "first " + clockText ((double) kit.sound->audio.size() / workRate) + " of " + clockText (kit.fileSeconds) : clockText (kit.fileSeconds);
    g.drawText (loading ? juce::String ("listening to the next one...") : hover ? juce::String ("let go to make a kit") : kit.error.isNotEmpty() ? kit.error
                        : length + theme::dot() + "click in the sound to move the " + juce::String (info ((Drum) selected).name).toLowerCase(),
                juce::Rectangle<float> (24.0f, 40.0f, 560.0f, 16.0f), juce::Justification::centredLeft);

    if (shape.isEmpty()) buildShape();
    const auto r = waveArea();
    const double at = -clock * 0.4;

    // The whole sound, pale...
    g.setGradientFill (theme::flowGradient (r, at, 3.0, 0.28f));
    g.fillPath (shape);

    // ...and in full colour, the bits that became drums. They glow while they play.
    for (int i = 0; i < numDrums; ++i)
    {
        const auto& m = kit.pads[(size_t) i].moment;
        if (kit.pads[(size_t) i].sample == nullptr) continue;
        const int used = std::min (m.length, (int) kit.pads[(size_t) i].sample->size());
        const float x = xFor (m.start), width = std::max (3.0f, xFor (m.start + used) - x);
        const float light = juce::jlimit (0.0f, 1.0f, lights[(size_t) i]);
        const juce::Rectangle<float> bit (x, r.getY(), width, r.getHeight());
        if (light > 0.02f)
        {
            g.setColour (theme::flow (at + 3.0 * (x - r.getX()) / r.getWidth()).withAlpha (0.16f * light));
            g.fillRoundedRectangle (bit.expanded (2.0f, 4.0f), 5.0f);
        }
        juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (bit.getSmallestIntegerContainer());
        g.setGradientFill (theme::flowGradient (r, at, 3.0));
        g.fillPath (shape);
    }

    // Where every pad starts: a dot under the sound, and a line with its name for the selected one.
    for (int i = 0; i < numDrums; ++i)
        if (i != selected)
        {
            g.setColour (theme::faint.interpolatedWith (theme::ink, juce::jlimit (0.0f, 1.0f, lights[(size_t) i])));
            g.fillEllipse (juce::Rectangle<float> (4.0f, 4.0f).withCentre ({ xFor (kit.pads[(size_t) i].moment.start), r.getBottom() + 10.0f }));
        }
    const float x = xFor (kit.pads[(size_t) selected].moment.start);
    g.setColour (theme::ink);
    g.fillRect (juce::Rectangle<float> (x - 0.5f, r.getY() - 6.0f, 1.0f, r.getHeight() + 16.0f));
    g.fillEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre ({ x, r.getBottom() + 10.0f }));
    const juce::String name (info ((Drum) selected).name);
    g.setFont (theme::text (11.0f));
    const float w = juce::GlyphArrangement::getStringWidth (theme::text (11.0f), name) + 16.0f;
    const auto chip = juce::Rectangle<float> (w, 18.0f).withCentre ({ juce::jlimit (r.getX() + w / 2.0f, r.getRight() - w / 2.0f, x), r.getY() - 11.0f });
    g.fillRoundedRectangle (chip, 9.0f);
    g.setColour (theme::card);
    g.drawText (name, chip, juce::Justification::centred);
}

void SoundView::pick (float x)
{
    const auto r = waveArea();
    const float part = juce::jlimit (0.0f, 1.0f, (x - r.getX()) / r.getWidth());
    if (onPick) onPick ((int) (part * (float) (kit.sound->audio.size() - 1)));
}

void SoundView::mouseDown (const juce::MouseEvent& e)
{
    if (! ready()) { if (onBrowse && kit.status != Kit::Status::loading) onBrowse(); }
    else if (waveArea().expanded (8.0f, 22.0f).contains (e.position)) pick (e.position.x);
}

void SoundView::mouseDrag (const juce::MouseEvent& e)
{
    if (ready() && waveArea().expanded (8.0f, 22.0f).contains (e.mouseDownPosition)) pick (e.position.x);
}

void SoundView::mouseMove (const juce::MouseEvent& e)
{
    if (ready()) setMouseCursor (waveArea().expanded (8.0f, 22.0f).contains (e.position) ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);
}
} // namespace atd
