#include "Look.h"

namespace atd
{
Knob::Knob (const juce::String& caption, bool fromCentre)
{
    setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    setRotaryParameters (juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
    setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    setTitle (caption);
    getProperties().set ("caption", caption);
    getProperties().set ("centre", fromCentre);
}

Look::Look()
{
    setColour (juce::TooltipWindow::backgroundColourId, theme::ink);
    setColour (juce::TooltipWindow::textColourId, theme::card);
    setColour (juce::TooltipWindow::outlineColourId, theme::ink);
}

void Look::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool down)
{
    const auto r = b.getLocalBounds().toFloat().reduced (0.5f);
    const float radius = r.getHeight() / 2.0f, alpha = b.isEnabled() ? 1.0f : 0.3f;
    if ((bool) b.getProperties()["primary"] || b.getToggleState())
    {
        g.setColour (theme::ink.brighter (down ? 0.35f : over ? 0.22f : 0.0f).withMultipliedAlpha (alpha));
        g.fillRoundedRectangle (r, radius);
        return;
    }
    g.setColour (theme::card.darker (down ? 0.07f : over ? 0.03f : 0.0f));
    g.fillRoundedRectangle (r, radius);
    g.setColour (theme::hairline.darker (0.04f).withMultipliedAlpha (alpha));
    g.drawRoundedRectangle (r, radius, 1.0f);
}

void Look::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool)
{
    const bool dark = (bool) b.getProperties()["primary"] || b.getToggleState();
    g.setColour (dark ? theme::card : theme::ink.withAlpha (b.isEnabled() ? 1.0f : 0.35f));
    g.setFont (theme::text (13.0f));
    g.drawText (b.getButtonText(), b.getLocalBounds(), juce::Justification::centred);
}

void Look::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float from, float to, juce::Slider& s)
{
    const auto caption = s.getProperties()["caption"].toString();
    const bool small = caption.isNotEmpty(), centred = s.getProperties()["centre"];
    const auto box = juce::Rectangle<int> (x, y, w, h).toFloat();
    const float size = small ? 44.0f : std::min (box.getWidth(), box.getHeight());
    const auto dial = small ? juce::Rectangle<float> (box.getCentreX() - size / 2.0f, box.getY() + 2.0f, size, size) : box.withSizeKeepingCentre (size, size);
    const auto c = dial.getCentre();
    const float thickness = small ? 3.5f : 6.0f, radius = size / 2.0f - thickness;
    const juce::PathStrokeType stroke (thickness, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
    const float alpha = s.isEnabled() ? 1.0f : 0.35f;

    juce::Path track, value;
    track.addCentredArc (c.x, c.y, radius, radius, 0.0f, from, to, true);
    g.setColour (theme::track);
    g.strokePath (track, stroke);
    const float angle = from + pos * (to - from);
    const float zero = centred ? from + (float) s.valueToProportionOfLength (0.0) * (to - from) : from;
    if (std::abs (angle - zero) > 0.01f)
    {
        value.addCentredArc (c.x, c.y, radius, radius, 0.0f, std::min (zero, angle), std::max (zero, angle), true);
        g.setGradientFill (theme::flowGradient (dial, 0.0, 2.0, alpha));
        g.strokePath (value, stroke);
    }
    const auto tip = c.getPointOnCircumference (radius, angle);
    g.setColour (theme::ink.withAlpha (alpha));
    g.fillEllipse (juce::Rectangle<float> (thickness, thickness).withCentre (tip).expanded (small ? 0.5f : 1.5f));

    const auto number = s.getTextFromValue (s.getValue());
    if (small)
    {
        g.setFont (theme::mono (10.5f));
        g.drawText (number, dial, juce::Justification::centred);
        g.setColour (theme::grey.withMultipliedAlpha (alpha));
        g.setFont (theme::mono (10.5f));
        g.drawText (caption, juce::Rectangle<float> (box.getX(), dial.getBottom() + 3.0f, box.getWidth(), 14.0f), juce::Justification::centred);
        return;
    }
    g.setFont (theme::light (32.0f));
    g.drawText (number, dial.translated (0.0f, -2.0f), juce::Justification::centred);
}

void Look::drawLinearSlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float, float, juce::Slider::SliderStyle, juce::Slider&)
{
    const auto line = juce::Rectangle<float> ((float) x, (float) y + (float) h / 2.0f - 1.5f, (float) w, 3.0f);
    g.setColour (theme::track.darker (0.04f));
    g.fillRoundedRectangle (line, 1.5f);
    g.setColour (theme::ink);
    g.fillRoundedRectangle (line.withRight (pos), 1.5f);
    g.fillEllipse (juce::Rectangle<float> (11.0f, 11.0f).withCentre ({ pos, line.getCentreY() }));
}
} // namespace atd
