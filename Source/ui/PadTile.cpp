#include "PadTile.h"
#include "Theme.h"

namespace atd
{
PadTile::PadTile (int p) : pad (p)
{
    setTitle (info ((Drum) p).name);
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

void PadTile::setDrum (SamplePtr newSample, int newChoice, int count)
{
    if (newSample != sample)
    {
        sample = std::move (newSample);
        shape.clear();
        if (sample != nullptr && ! sample->empty())
        {
            // Everything is drawn on the same scale of time and loudness as the drum itself: quiet hats
            // fill the tile as much as a kick does.
            constexpr int points = 90;
            const int n = (int) sample->size();
            std::vector<float> peaks ((size_t) points, 0.0f);
            float top = 1.0e-6f;
            for (int i = 0; i < n; ++i)
            {
                auto& v = peaks[(size_t) ((juce::int64) i * points / n)];
                v = std::max (v, std::abs ((*sample)[(size_t) i]));
                top = std::max (top, v);
            }
            shape.startNewSubPath (0.0f, 0.5f);
            for (int i = 0; i < points; ++i) shape.lineTo ((float) i / (points - 1), 0.5f - 0.5f * peaks[(size_t) i] / top);
            for (int i = points - 1; i >= 0; --i) shape.lineTo ((float) i / (points - 1), 0.5f + 0.5f * peaks[(size_t) i] / top);
            shape.closeSubPath();
        }
    }
    choice = newChoice;
    choices = count;
    repaint();
}

void PadTile::setSelected (bool now) { if (selected != now) { selected = now; repaint(); } }

void PadTile::setLight (float now)
{
    now = juce::jlimit (0.0f, 1.0f, now);
    if (now < 0.01f) now = 0.0f;
    if (std::abs (now - light) > 0.004f || (now <= 0.0f && light > 0.0f)) { light = now; repaint(); }
}

juce::Rectangle<float> PadTile::arrow (bool next) const
{
    const auto b = getLocalBounds().toFloat();
    return { next ? 62.0f : 8.0f, b.getBottom() - 34.0f, 24.0f, 26.0f };
}

void PadTile::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    const bool has = sample != nullptr;
    g.setColour (theme::card);
    g.fillRoundedRectangle (b, theme::tileRadius);
    const bool chosen = selected && has;
    g.setColour (chosen ? theme::ink : over && has ? theme::faint : theme::hairline);
    g.drawRoundedRectangle (b.reduced (chosen ? 0.75f : 0.5f), theme::tileRadius, chosen ? 1.5f : 1.0f);
    if (light > 0.0f)
    {
        g.setGradientFill (theme::flowGradient (b, pad * 0.5, 2.0, light));
        g.drawRoundedRectangle (b.reduced (1.0f), theme::tileRadius, 2.0f);
    }

    g.setColour (has ? theme::ink : theme::faint);
    g.setFont (theme::text (13.5f));
    g.drawText (info ((Drum) pad).name, juce::Rectangle<float> (14.0f, 11.0f, 100.0f, 18.0f), juce::Justification::centredLeft);
    g.setColour (has ? theme::grey : theme::faint);
    g.setFont (theme::mono (10.5f));
    g.drawText (juce::MidiMessage::getMidiNoteName (info ((Drum) pad).note, true, true, 3), b.withTrimmedRight (14.0f).withY (11.0f).withHeight (18.0f), juce::Justification::centredRight);
    if (! has)
        return;

    const auto area = juce::Rectangle<float> (14.0f, 40.0f, b.getWidth() - 28.0f, b.getHeight() - 84.0f);
    const auto place = juce::AffineTransform::scale (area.getWidth(), area.getHeight()).translated (area.getTopLeft());
    g.setGradientFill (theme::flowGradient (area, pad * 0.5, 2.0, 0.14f + 0.5f * light));
    g.fillPath (shape, place);
    g.setGradientFill (theme::flowGradient (area, pad * 0.5, 2.0));
    g.strokePath (shape, juce::PathStrokeType (1.2f), place);

    // < 2/8 >
    g.setColour (theme::ink);
    g.setFont (theme::mono (11.0f));
    const auto row = b.withTop (b.getBottom() - 34.0f).withHeight (26.0f);
    if (choices > 1)
    {
        for (const bool next : { false, true })
        {
            const auto c = arrow (next).getCentre();
            const float d = next ? 2.2f : -2.2f;
            juce::Path p;
            p.startNewSubPath (c.x - d, c.y - 4.5f);
            p.lineTo (c.x + d, c.y);
            p.lineTo (c.x - d, c.y + 4.5f);
            g.strokePath (p, juce::PathStrokeType (1.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        g.drawText (choice < 0 ? juce::String ("yours") : juce::String (choice + 1) + "/" + juce::String (choices), row.withX (30.0f).withWidth (34.0f), juce::Justification::centred);
    }
    g.setColour (over ? theme::ink : theme::faint);
    g.setFont (theme::mono (10.5f));
    g.drawText ("drag me", row.withTrimmedRight (14.0f), juce::Justification::centredRight);
}

void PadTile::mouseDown (const juce::MouseEvent& e)
{
    dragging = false;
    pressedArrow = false;
    if (choices > 1)
        for (const bool next : { false, true })
            if (arrow (next).expanded (3.0f).contains (e.position))
            {
                pressedArrow = true;
                if (onStep) onStep (next ? 1 : -1);
                return;
            }
    if (onPlay) onPlay();
}

void PadTile::mouseDrag (const juce::MouseEvent& e)
{
    if (sample == nullptr || dragging || pressedArrow || e.getDistanceFromDragStart() < 8)
        return;
    dragging = true;
    if (onDragOut) onDragOut();
}
} // namespace atd
