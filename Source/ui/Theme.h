#pragma once

#include "BinaryData.h"
#include <juce_gui_basics/juce_gui_basics.h>

// The FortyVolts look: white cards with hairline borders on a light ground, black text, and one
// flowing gradient for whatever is alive.
namespace atd::theme
{
inline const juce::Colour ground { 0xfffafafa }, card { 0xffffffff }, hairline { 0xffececec }, ink { 0xff0a0a0a },
                          grey { 0xff8a8a8a }, faint { 0xffb4b4b4 }, track { 0xffefefef }, warning { 0xffd0021b };

constexpr float cardRadius = 20.0f, tileRadius = 16.0f;

// The gradient's colours, going round: violet, sky, mint, amber, pink. `at` is a position on the round.
inline juce::Colour flow (double at)
{
    static const juce::Colour colours[] { juce::Colour (0xff7b61ff), juce::Colour (0xff00b7ff), juce::Colour (0xff00d9a0),
                                          juce::Colour (0xffffb547), juce::Colour (0xffff5c8a) };
    at -= std::floor (at / 5.0) * 5.0;
    const int i = std::min (4, (int) at);
    return colours[i].interpolatedWith (colours[(i + 1) % 5], (float) (at - i));
}

// Left to right over `area`, showing `span` colours, starting at `at`.
inline juce::ColourGradient flowGradient (juce::Rectangle<float> area, double at, double span, float alpha = 1.0f)
{
    juce::ColourGradient g (flow (at).withAlpha (alpha), area.getTopLeft(), flow (at + span).withAlpha (alpha), area.getTopRight(), false);
    constexpr int stops = 12;
    for (int i = 1; i < stops; ++i) g.addColour ((double) i / stops, flow (at + span * i / stops).withAlpha (alpha));
    return g;
}

// Every typeface is made once, and kept until JUCE shuts down (which is when the last plugin closes).
// Not longer: at the very end of a Mac program, letting go of a typeface crashes it.
struct Faces : private juce::DeletedAtShutdown
{
    static Faces& get()
    {
        if (instance == nullptr) instance = new Faces();
        return *instance;
    }
    std::map<const char*, juce::Typeface::Ptr> made;

private:
    ~Faces() override { instance = nullptr; }
    static inline Faces* instance = nullptr;
};

inline juce::Font make (const char* data, int size, float height)
{
    auto& face = Faces::get().made[data];
    if (face == nullptr) face = juce::Typeface::createSystemTypefaceFor (data, (size_t) size);
    return juce::Font (juce::FontOptions (face).withHeight (height));
}
inline juce::Font text (float height)  { return make (BinaryData::GeistMedium_ttf, BinaryData::GeistMedium_ttfSize, height); }
inline juce::Font light (float height) { return make (BinaryData::GeistLight_ttf, BinaryData::GeistLight_ttfSize, height); }
inline juce::Font mono (float height)  { return make (BinaryData::GeistMonoRegular_ttf, BinaryData::GeistMonoRegular_ttfSize, height); }
inline juce::Font wide (float height)  { return make (BinaryData::MichromaRegular_ttf, BinaryData::MichromaRegular_ttfSize, height).withExtraKerningFactor (0.14f); }

inline void drawCard (juce::Graphics& g, juce::Rectangle<float> r, float radius, bool shadow)
{
    if (shadow)
    {
        juce::Path p;
        p.addRoundedRectangle (r.reduced (18.0f, 6.0f).translated (0.0f, 14.0f), radius);
        juce::DropShadow (juce::Colours::black.withAlpha (0.07f), 28, {}).drawForPath (g, p);
    }
    g.setColour (card);
    g.fillRoundedRectangle (r, radius);
    g.setColour (hairline);
    g.drawRoundedRectangle (r.reduced (0.5f), radius, 1.0f);
}

inline juce::String dot() { return "  " + juce::String::charToString ((juce::juce_wchar) 0x00b7) + "  "; }
} // namespace atd::theme
