#include "SoundView.h"
#include "Theme.h"

namespace atd
{
namespace
{
constexpr int perExtreme = 256;
constexpr double closest = 0.0015 * workRate; // zoom in to at most this many samples

juce::String clockText (double seconds)
{
    const int s = juce::roundToInt (seconds);
    return juce::String (s / 60) + ":" + juce::String (s % 60).paddedLeft ('0', 2);
}

juce::String lengthText (double samples)
{
    const double ms = samples / workRate * 1000.0;
    return ms < 10.0 ? juce::String (ms, 1) + " ms" : ms < 1000.0 ? juce::String (juce::roundToInt (ms)) + " ms" : juce::String (ms / 1000.0, 2) + " s";
}

juce::String speedText (double speed)
{
    const double times = speed < 1.0 ? 1.0 / speed : speed;
    if (times < 1.05) return "at its own speed";
    const bool whole = times > 9.95 || std::abs (times - std::round (times)) < 0.05;
    return (speed < 1.0 ? "slowed down " : "sped up ") + juce::String (times, whole ? 0 : 1) + "x";
}
} // namespace

juce::Rectangle<float> SoundView::wholeArea() const { return { 24.0f, 72.0f, (float) getWidth() - 48.0f, 34.0f }; }
juce::Rectangle<float> SoundView::zoomArea() const  { return { 24.0f, 132.0f, 548.0f, (float) getHeight() - 132.0f - 36.0f }; }

float SoundView::xInWhole (double sample) const { return wholeArea().getX() + wholeArea().getWidth() * (float) (sample / std::max (1, size())); }
float SoundView::xInZoom (double sample) const  { return zoomArea().getX() + zoomArea().getWidth() * (float) ((sample - seen.start) / seen.length); }
double SoundView::sampleInZoom (float x) const  { return seen.start + (x - zoomArea().getX()) / zoomArea().getWidth() * seen.length; }

void SoundView::setKit (const Kit& newKit)
{
    const bool other = newKit.sound != kit.sound;
    const auto was = kit.pads[(size_t) selected].moment;
    kit = newKit;
    if (other)
    {
        shape.clear();
        extremes.clear();
        if (kit.sound != nullptr)
        {
            const auto& x = kit.sound->audio;
            extremes.reserve (x.size() / perExtreme + 1);
            for (size_t i = 0; i < x.size(); i += perExtreme)
            {
                const auto [lo, hi] = std::minmax_element (x.begin() + (std::ptrdiff_t) i, x.begin() + (std::ptrdiff_t) std::min (x.size(), i + perExtreme));
                extremes.push_back ({ *lo, *hi });
            }
            seen = { 0.0, (double) size() }; // it glides in from the whole sound
        }
    }
    // Follow the pad when it moves elsewhere; not when the user adjusts it in the zoomed view.
    const bool moved = was.start != moment().start || was.length != moment().length;
    if (kit.sound != nullptr && (other || (moved && (follow || kit.pads[(size_t) selected].customStart < 0))))
        show (framed());
    setMouseCursor (kit.sound != nullptr ? juce::MouseCursor::NormalCursor : juce::MouseCursor::PointingHandCursor);
    repaint();
}

void SoundView::setSelected (int pad)
{
    selected = pad;
    if (kit.sound != nullptr) show (framed());
    repaint();
}

void SoundView::setHover (bool over) { if (hover != over) { hover = over; repaint(); } }

void SoundView::setLights (const std::array<float, numDrums>& now, double seconds)
{
    // Only draws when something moves: a pad is playing, the view is gliding, or a file is being worked on.
    bool moving = kit.status == Kit::Status::loading || hover || gliding;
    for (size_t i = 0; i < now.size(); ++i) moving = moving || now[i] > 0.01f || lights[i] > 0.01f;
    lights = now;
    if (gliding)
    {
        // Zooming looks even when the length changes by the same factor every frame, and the start follows
        // the length, so the place that's zoomed in on stays where it is.
        const double part = 1.0 - std::exp (-seconds * 11.0), length = seen.length * std::pow (target.length / seen.length, part);
        const double along = std::abs (target.length / seen.length - 1.0) > 0.001 ? (seen.length - length) / (seen.length - target.length) : part;
        seen = { seen.start + (target.start - seen.start) * along, length };
        if (std::abs (seen.start - target.start) < target.length * 0.002 && std::abs (seen.length / target.length - 1.0) < 0.002) { seen = target; gliding = false; }
    }
    if (! moving) return;
    clock += seconds;
    repaint();
}

SoundView::Range SoundView::framed() const
{
    const double length = juce::jlimit (closest, std::max (closest, (double) size()), moment().length * 1.6);
    return { moment().start - (length - moment().length) * 0.4, length };
}

void SoundView::show (Range r)
{
    r.length = juce::jlimit (closest, std::max (closest, (double) size()), r.length);
    r.start = juce::jlimit (0.0, std::max (0.0, size() - r.length), r.start);
    target = r;
    gliding = true;
}

void SoundView::zoomBy (double factor, double around)
{
    if (kit.sound == nullptr) return;
    const auto from = gliding ? target : seen;
    const double length = juce::jlimit (closest, std::max (closest, (double) size()), from.length * factor);
    show ({ from.start + (from.length - length) * around, length });
}

// The wave between two samples: as an outline of its extremes, or as the line itself when zoomed in far.
juce::Path SoundView::wave (Range r, juce::Rectangle<float> area, float gain) const
{
    const auto& x = kit.sound->audio;
    const int points = std::max (2, (int) area.getWidth() * 2), n = (int) x.size();
    const float half = area.getHeight() / 2.0f, middle = area.getCentreY();
    const double perPoint = r.length / points;
    const auto y = [&] (float v) { return middle - juce::jlimit (-1.0f, 1.0f, v * gain) * half; };
    const auto at = [&] (int p) { return area.getX() + area.getWidth() * (float) p / (float) points; };
    juce::Path path;
    std::vector<std::pair<float, float>> range ((size_t) points + 1);
    for (int p = 0; p <= points; ++p)
    {
        const double from = r.start + p * perPoint;
        float lo = 1.0f, hi = -1.0f;
        const auto add = [&] (float a, float b) { lo = std::min (lo, a); hi = std::max (hi, b); };
        if (perPoint > perExtreme)
            for (int i = std::max (0, (int) (from / perExtreme)); i <= std::min ((int) extremes.size() - 1, (int) ((from + perPoint) / perExtreme)); ++i) add (extremes[(size_t) i].first, extremes[(size_t) i].second);
        else
        {
            const auto value = [&] (double place)
            {
                const int i = (int) std::floor (place);
                const auto sample = [&] (int k) { return k >= 0 && k < n ? x[(size_t) k] : 0.0f; };
                return sample (i) + (sample (i + 1) - sample (i)) * (float) (place - i);
            };
            add (value (from), value (from));
            add (value (from + perPoint), value (from + perPoint)); // so neighbours always touch
            for (int i = (int) std::ceil (from); i < from + perPoint; ++i) if (i >= 0 && i < n) add (x[(size_t) i], x[(size_t) i]);
        }
        range[(size_t) p] = lo > hi ? std::pair<float, float> { 0.0f, 0.0f } : std::pair<float, float> { lo, hi };
    }
    const float thin = 0.7f; // silence is still a line
    path.startNewSubPath (at (0), y (range[0].second) - thin);
    for (int p = 1; p <= points; ++p) path.lineTo (at (p), y (range[(size_t) p].second) - thin);
    for (int p = points; p >= 0; --p) path.lineTo (at (p), y (range[(size_t) p].first) + thin);
    path.closeSubPath();
    return path;
}

//==============================================================================
void SoundView::paint (juce::Graphics& g)
{
    const auto all = getLocalBounds().toFloat();
    if (hover)
    {
        g.setGradientFill (theme::flowGradient (all, -clock, 3.0));
        g.drawRoundedRectangle (all.reduced (1.0f), theme::cardRadius, 2.0f);
    }

    const bool loading = kit.status == Kit::Status::loading;
    if (kit.sound == nullptr)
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

    // Name, and what's going on.
    g.setColour (theme::ink);
    g.setFont (theme::text (15.0f));
    g.drawText (kit.name, juce::Rectangle<float> (24.0f, 18.0f, 460.0f, 20.0f), juce::Justification::centredLeft);
    g.setFont (theme::mono (11.0f));
    g.setColour (kit.error.isNotEmpty() ? theme::warning : theme::grey);
    const auto length = kit.shortened ? "first " + clockText ((double) size() / workRate) + " of " + clockText (kit.fileSeconds) : clockText (kit.fileSeconds);
    g.drawText (loading ? juce::String ("listening to the next one...") : hover ? juce::String ("let go to make a kit") : kit.error.isNotEmpty() ? kit.error
                        : length + theme::dot() + "drag the coloured part, or its ends, to change the " + juce::String (info ((Drum) selected).name).toLowerCase(),
                juce::Rectangle<float> (24.0f, 40.0f, 600.0f, 16.0f), juce::Justification::centredLeft);
    drawWhole (g);
    drawZoom (g);
}

void SoundView::drawWhole (juce::Graphics& g)
{
    const auto r = wholeArea();
    const double at = -clock * 0.4;
    if (shape.isEmpty()) shape = wave ({ 0.0, (double) size() }, r, 1.0f);

    // The whole sound, pale, and in full colour the bits that became drums. They glow while they play.
    g.setGradientFill (theme::flowGradient (r, at, 3.0, 0.28f));
    g.fillPath (shape);
    for (int i = 0; i < numDrums; ++i)
    {
        const auto& m = kit.pads[(size_t) i].moment;
        const float x = xInWhole (m.start), width = std::max (3.0f, xInWhole (m.start + m.length) - x);
        const juce::Rectangle<float> bit (x, r.getY(), width, r.getHeight());
        if (const float light = juce::jlimit (0.0f, 1.0f, lights[(size_t) i]); light > 0.02f)
        {
            g.setColour (theme::flow (at + 3.0 * (x - r.getX()) / r.getWidth()).withAlpha (0.18f * light));
            g.fillRoundedRectangle (bit.expanded (1.0f, 2.0f), 4.0f);
        }
        juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (bit.getSmallestIntegerContainer());
        g.setGradientFill (theme::flowGradient (r, at, 3.0));
        g.fillPath (shape);
    }

    // The part that's shown larger, and lines from it to there: a magnifying glass.
    const auto z = zoomArea();
    const float x1 = std::max (r.getX(), xInWhole (seen.start)), x2 = std::max (x1 + 2.0f, std::min (r.getRight(), xInWhole (seen.start + seen.length)));
    juce::Path beam;
    beam.startNewSubPath (x1, r.getBottom() + 3.0f);
    beam.lineTo (x2, r.getBottom() + 3.0f);
    beam.lineTo (z.getRight(), z.getY());
    beam.lineTo (z.getX(), z.getY());
    beam.closeSubPath();
    g.setGradientFill (juce::ColourGradient (theme::ink.withAlpha (0.10f), 0.0f, r.getBottom(), theme::ink.withAlpha (0.02f), 0.0f, z.getY(), false));
    g.fillPath (beam);
    g.setColour (theme::ink.withAlpha (0.55f));
    g.drawRoundedRectangle (juce::Rectangle<float>::leftTopRightBottom (x1, r.getY() - 3.0f, x2, r.getBottom() + 3.0f), std::min (4.0f, (x2 - x1) / 2.0f), 1.0f);
}

void SoundView::drawZoom (juce::Graphics& g)
{
    const auto r = zoomArea();
    const double at = -clock * 0.4 + 0.5 * selected;
    const auto& m = moment();
    g.setColour (theme::ground);
    g.fillRoundedRectangle (r, 10.0f);

    juce::Path glass;
    glass.addRoundedRectangle (r, 10.0f);
    const float from = xInZoom (m.start), to = std::max (from + 1.0f, xInZoom (m.start + m.length));
    const auto part = juce::Rectangle<float>::leftTopRightBottom (from, r.getY(), to, r.getBottom());
    {
        juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (glass);

        // As large as the part's loudest place fits.
        float top = 0.002f;
        const int first = juce::jlimit (0, size(), m.start), last = juce::jlimit (first, size(), m.start + m.length);
        if (last - first > perExtreme * 8)
            for (int i = first / perExtreme; i < last / perExtreme; ++i) top = std::max ({ top, -extremes[(size_t) i].first, extremes[(size_t) i].second });
        else
            for (int i = first; i < last; ++i) top = std::max (top, std::abs (kit.sound->audio[(size_t) i]));
        const auto path = wave (seen, r.reduced (0.0f, 10.0f), 1.0f / top);

        const float light = juce::jlimit (0.0f, 1.0f, lights[(size_t) selected]);
        g.setGradientFill (theme::flowGradient (part, at, 2.0, 0.10f + 0.12f * light));
        g.fillRect (part);
        g.setGradientFill (theme::flowGradient (r, at, 2.0, 0.22f));
        g.fillPath (path);
        g.reduceClipRegion (part.getSmallestIntegerContainer());
        g.setGradientFill (theme::flowGradient (part, at, 2.0));
        g.fillPath (path);
    }
    // Its ends, to take hold of.
    for (const float x : { from, to })
        if (x > r.getX() - 1.0f && x < r.getRight() + 1.0f)
        {
            g.setColour (theme::ink);
            g.fillRect (juce::Rectangle<float> (x - 0.5f, r.getY(), 1.0f, r.getHeight()));
            const auto grip = juce::Rectangle<float> (7.0f, 22.0f).withCentre ({ x, r.getCentreY() });
            g.fillRoundedRectangle (grip, 3.5f);
            g.setColour (theme::card);
            g.fillRect (juce::Rectangle<float> (1.0f, 8.0f).withCentre (grip.getCentre()));
        }

    // How much of the sound it is, and what happens to it.
    g.setColour (theme::grey);
    g.setFont (theme::mono (10.5f));
    const auto row = r.withY (r.getBottom() + 9.0f).withHeight (16.0f);
    g.drawText (lengthText (m.length) + " of it, " + speedText (kit.pads[(size_t) selected].speed), row, juce::Justification::centredLeft);
    g.drawText ("scroll to zoom", row.withTrimmedRight (58.0f), juce::Justification::centredRight);
}

//==============================================================================
SoundView::Grab SoundView::grabAt (juce::Point<float> p) const
{
    if (wholeArea().expanded (6.0f, 8.0f).contains (p)) return Grab::whole;
    if (! zoomArea().expanded (6.0f, 0.0f).contains (p)) return Grab::nothing;
    const float from = xInZoom (moment().start), to = xInZoom (moment().start + moment().length);
    // When the part is tiny on screen its ends reach outwards, so it can still be moved.
    const float inside = std::min (6.0f, (to - from) / 4.0f);
    if (p.x > from - 7.0f && p.x < from + inside) return Grab::start;
    if (p.x > to - inside && p.x < to + 7.0f) return Grab::end;
    return p.x > from && p.x < to ? Grab::part : Grab::place;
}

void SoundView::mouseDown (const juce::MouseEvent& e)
{
    if (kit.sound == nullptr) { if (onBrowse && kit.status != Kit::Status::loading) onBrowse(); return; }
    grabbed = grabAt (e.position);
    before = moment();
    sent = -1;
    if (grabbed == Grab::whole || grabbed == Grab::place) mouseDrag (e);
}

void SoundView::mouseDrag (const juce::MouseEvent& e)
{
    if (kit.sound == nullptr || grabbed == Grab::nothing || onPick == nullptr)
        return;
    const int moved = juce::roundToInt ((e.position.x - e.mouseDownPosition.x) / zoomArea().getWidth() * seen.length);
    // Lands on the start of a hit when it's a few pixels away.
    const int snap = std::min ((int) (0.02 * workRate), juce::roundToInt (6.0 / zoomArea().getWidth() * seen.length));
    constexpr int shortest = (int) (0.001 * workRate);
    int start = before.start, length = before.length, value = 0;
    switch (grabbed)
    {
        case Grab::whole:
            start = value = juce::roundToInt (juce::jlimit (0.0f, 1.0f, (e.position.x - wholeArea().getX()) / wholeArea().getWidth()) * (float) (size() - 1));
            length = 0;
            break;
        case Grab::place:
            start = value = (int) sampleInZoom (e.position.x);
            length = 0;
            break;
        case Grab::part:
            start = value = before.start + moved;
            break;
        case Grab::start:
            start = value = juce::jlimit (0, before.start + before.length - shortest, before.start + moved);
            length = before.start + before.length - start;
            break;
        case Grab::end:
            length = value = juce::jlimit (shortest, std::max (shortest, size() - before.start), before.length + moved);
            break;
        case Grab::nothing: return;
    }
    if (value == sent || (moved == 0 && grabbed != Grab::whole && grabbed != Grab::place && sent < 0)) return;
    sent = value;
    follow = grabbed == Grab::whole;
    const bool ends = grabbed == Grab::start || grabbed == Grab::end;
    onPick (juce::jlimit (0, size() - 1, start), length, ends ? 0 : grabbed == Grab::whole ? (int) (0.02 * workRate) : snap);
}

void SoundView::mouseMove (const juce::MouseEvent& e)
{
    if (kit.sound == nullptr) return;
    const auto what = grabAt (e.position);
    setMouseCursor (what == Grab::start || what == Grab::end ? juce::MouseCursor::LeftRightResizeCursor
                    : what == Grab::part                     ? juce::MouseCursor::DraggingHandCursor
                    : what == Grab::nothing                  ? juce::MouseCursor::NormalCursor
                                                             : juce::MouseCursor::PointingHandCursor);
}

void SoundView::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (kit.sound != nullptr && zoomArea().contains (e.position)) show (framed());
}

void SoundView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (kit.sound == nullptr || ! zoomArea().contains (e.position)) return;
    const auto from = gliding ? target : seen;
    if (std::abs (w.deltaX) > std::abs (w.deltaY) || e.mods.isShiftDown())
        show ({ from.start - (std::abs (w.deltaX) > std::abs (w.deltaY) ? w.deltaX : w.deltaY) * from.length * 0.8, from.length });
    else
        zoomBy (std::pow (2.0, -w.deltaY * 2.5), (e.position.x - zoomArea().getX()) / zoomArea().getWidth());
}

void SoundView::mouseMagnify (const juce::MouseEvent& e, float scale)
{
    if (scale > 0.0f) zoomBy (1.0 / scale, (e.position.x - zoomArea().getX()) / zoomArea().getWidth());
}
} // namespace atd
