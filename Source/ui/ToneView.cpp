#include "ToneView.h"
#include "Theme.h"
#include "core/DrumMaker.h"

#include <juce_dsp/juce_dsp.h>

namespace atd
{
namespace
{
constexpr double lowestHz = 30.0, highestHz = 18000.0, mostDb = 24.0;
constexpr const char* gains[] = { "low", "mid", "high" };
constexpr const char* freqs[] = { "lowHz", "midHz", "highHz" };
constexpr const char* names[] = { "lows", "middle", "highs" };

juce::String hzText (double hz) { return hz < 1000.0 ? juce::String (juce::roundToInt (hz)) + " Hz" : juce::String (hz / 1000.0, 1) + " kHz"; }
} // namespace

ToneView::ToneView (juce::AudioProcessorValueTreeState& p) : parameters (p) { setTitle ("Frequencies"); }

float ToneView::xFor (double hz) const { return graph().getX() + graph().getWidth() * (float) (std::log (hz / lowestHz) / std::log (highestHz / lowestHz)); }
double ToneView::hzAt (float x) const  { return lowestHz * std::pow (highestHz / lowestHz, (x - graph().getX()) / graph().getWidth()); }
float ToneView::yFor (double db) const { return graph().getCentreY() - (float) (db / mostDb) * (graph().getHeight() / 2.0f - 8.0f); }

juce::RangedAudioParameter& ToneView::parameter (int point, bool frequency) const
{
    return *parameters.getParameter (DrumAudioProcessor::padParameter (pad, (frequency ? freqs : gains)[point]));
}

Tone ToneView::tone() const
{
    Tone t;
    for (int i = 0; i < 3; ++i)
    {
        const auto value = [&] (bool frequency) { auto& p = parameter (i, frequency); return p.convertFrom0to1 (p.getValue()); };
        t.points[(size_t) i] = { value (true), value (false) };
    }
    return t;
}

juce::Point<float> ToneView::placeOf (int point) const
{
    const auto p = tone().points[(size_t) point];
    return { xFor (p.hz), yFor (p.db) };
}

int ToneView::pointAt (juce::Point<float> place) const
{
    int nearest = -1;
    float distance = 16.0f;
    for (int i = 0; i < 3; ++i)
        if (const float d = placeOf (i).getDistanceFrom (place); d < distance) { nearest = i; distance = d; }
    return nearest;
}

void ToneView::setPad (int newPad)
{
    pad = newPad;
    dragged = -1;
    sample = nullptr; // (drawn again by the setDrum that follows)
    start = -1;
    repaint();
}

void ToneView::setDrum (const Kit& kit)
{
    const auto& p = kit.pads[(size_t) pad];
    if (p.sample != sample || kit.sound == nullptr)
    {
        sample = p.sample;
        hill = sample != nullptr ? outline (*sample, 0, (int) sample->size()) : juce::Path();
    }
    if (kit.sound != sound || p.moment.start != start || p.moment.length != length)
    {
        sound = kit.sound;
        start = p.moment.start;
        length = p.moment.length;
        source = sound != nullptr ? outline (sound->audio, start, length) : juce::Path();
    }
    repaint();
}

void ToneView::update()
{
    const auto now = tone();
    for (size_t i = 0; i < 3; ++i)
        if (std::abs (now.points[i].hz - drawn.points[i].hz) > 0.01f || std::abs (now.points[i].db - drawn.points[i].db) > 0.01f) { repaint(); return; }
}

juce::Path ToneView::outline (const std::vector<float>& audio, int from, int count) const
{
    constexpr int order = 14, size = 1 << order;
    std::vector<float> b ((size_t) size * 2, 0.0f);
    count = std::min ({ count, size, (int) audio.size() - from });
    for (int i = 0; i < count; ++i) b[(size_t) i] = audio[(size_t) (from + i)] * std::min (1.0f, (float) (count - i) / (0.2f * (float) count + 1.0f)); // (its end fades, or it would add highs)
    juce::dsp::FFT (order).performFrequencyOnlyForwardTransform (b.data(), true);

    // A third of an octave wide at every place, the way ears hear it.
    const auto r = graph();
    std::vector<double> sums ((size_t) size / 2 + 2, 0.0);
    for (int k = 0; k <= size / 2; ++k) sums[(size_t) k + 1] = sums[(size_t) k] + (double) b[(size_t) k] * b[(size_t) k];
    const auto upTo = [&] (double bin)
    {
        bin = juce::jlimit (0.0, size / 2.0, bin);
        const int k = (int) bin;
        return sums[(size_t) k] + (sums[(size_t) std::min (size / 2 + 1, k + 1)] - sums[(size_t) k]) * (bin - k);
    };
    constexpr int points = 100;
    std::vector<double> levels;
    double top = -200.0;
    for (int i = 0; i <= points; ++i)
    {
        const double bin = lowestHz * std::pow (highestHz / lowestHz, (double) i / points) * size / workRate;
        levels.push_back (10.0 * std::log10 (upTo (bin * 1.122) - upTo (bin / 1.122) + 1.0e-12));
        top = std::max (top, levels.back());
    }
    juce::Path path;
    path.startNewSubPath (r.getBottomLeft());
    for (int i = 0; i <= points; ++i)
        path.lineTo (r.getX() + r.getWidth() * (float) i / points, r.getBottom() - (float) juce::jlimit (0.0, 1.0, (levels[(size_t) i] - top + 48.0) / 48.0) * (r.getHeight() - 14.0f));
    path.lineTo (r.getBottomRight());
    path.closeSubPath();
    return path;
}

void ToneView::paint (juce::Graphics& g)
{
    drawn = tone();
    const auto r = graph();
    const double colour = 0.5 * pad;
    g.setColour (theme::ground);
    g.fillRoundedRectangle (r, 10.0f);
    juce::Path glass;
    glass.addRoundedRectangle (r, 10.0f);
    const auto filters = DrumMaker::filters (drawn);
    juce::Path curve;
    for (float x = r.getX(); x <= r.getRight(); x += 2.0f)
    {
        double db = 0.0;
        for (auto& f : filters) db += f.gainDb (hzAt (x), workRate);
        const juce::Point<float> p (x, yFor (db));
        x <= r.getX() ? curve.startNewSubPath (p) : curve.lineTo (p);
    }
    {
        juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (glass);
        g.setColour (theme::ink.withAlpha (0.07f)); // the bit of sound
        g.fillPath (source);
        g.setGradientFill (theme::flowGradient (r, colour, 2.0, 0.30f)); // the drum made from it
        g.fillPath (hill);
        g.setGradientFill (theme::flowGradient (r, colour, 2.0));
        g.strokePath (hill, juce::PathStrokeType (1.2f));
        g.setColour (theme::ink);
        g.strokePath (curve, juce::PathStrokeType (1.4f));
    }
    const int active = dragged >= 0 ? dragged : over;
    for (int i = 0; i < 3; ++i)
    {
        const auto dot = juce::Rectangle<float> (13.0f, 13.0f).withCentre (placeOf (i));
        g.setColour (theme::card);
        g.fillEllipse (dot.expanded (1.5f));
        g.setColour (theme::ink);
        if (i == active) g.fillEllipse (dot); else g.drawEllipse (dot.reduced (0.75f), 1.5f);
    }

    const auto row = r.withY (r.getBottom() + 9.0f).withHeight (16.0f);
    g.setFont (theme::mono (10.5f));
    g.setColour (theme::grey);
    if (active >= 0)
    {
        const auto p = drawn.points[(size_t) active];
        g.setColour (theme::ink);
        g.drawText (juce::String (names[active]) + "  " + (p.db > 0.0f ? "+" : "") + juce::String (p.db, 1) + " dB  " + hzText (p.hz), row, juce::Justification::centredLeft);
        return;
    }
    for (auto [hz, label] : { std::pair<double, const char*> { 100.0, "100" }, { 1000.0, "1k" }, { 10000.0, "10k" } })
        g.drawText (label, juce::Rectangle<float> (40.0f, 16.0f).withCentre ({ xFor (hz), row.getCentreY() }), juce::Justification::centred);
}

//==============================================================================
void ToneView::mouseDown (const juce::MouseEvent& e)
{
    dragged = pointAt (e.position);
    if (dragged < 0) return;
    offset = placeOf (dragged) - e.position;
    parameter (dragged, false).beginChangeGesture();
    parameter (dragged, true).beginChangeGesture();
}

void ToneView::mouseDrag (const juce::MouseEvent& e)
{
    if (dragged < 0) return;
    const auto place = e.position + offset;
    const auto set = [&] (bool frequency, double value) { auto& p = parameter (dragged, frequency); p.setValueNotifyingHost (p.convertTo0to1 ((float) value)); };
    double db = (graph().getCentreY() - place.y) / (graph().getHeight() / 2.0f - 8.0f) * mostDb;
    if (std::abs (db) < 0.6) db = 0.0;
    set (false, juce::jlimit (-mostDb, mostDb, db));
    set (true, juce::jlimit (30.0, 16000.0, hzAt (place.x)));
    repaint();
}

void ToneView::mouseUp (const juce::MouseEvent&)
{
    if (dragged < 0) return;
    parameter (dragged, false).endChangeGesture();
    parameter (dragged, true).endChangeGesture();
    dragged = -1;
    repaint();
}

void ToneView::mouseMove (const juce::MouseEvent& e)
{
    const int now = pointAt (e.position);
    setMouseCursor (now >= 0 ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
    if (now != over) { over = now; repaint(); }
}

void ToneView::mouseDoubleClick (const juce::MouseEvent& e)
{
    const int point = pointAt (e.position);
    if (point < 0) return;
    for (const bool frequency : { false, true })
    {
        auto& p = parameter (point, frequency);
        p.beginChangeGesture();
        p.setValueNotifyingHost (p.getDefaultValue());
        p.endChangeGesture();
    }
    repaint();
}
} // namespace atd
