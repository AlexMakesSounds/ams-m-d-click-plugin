#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

// The ShiftForge look (same fonts, colours and box style), used by AMS M-D-Click.
// Fonts are built into the plugin (Fonts/ folder), so the UI looks the same on every computer.
namespace mdcui::theme
{
constexpr float kFontScale      = 0.95f;   // "Text size" in the designer
constexpr float kHeadingKerning = 0.10f;   // letter spacing of box titles and chips
constexpr float kLogoKerning    = 0.10f;
constexpr float kPanelRadius    = 14.0f;   // box corners
constexpr float kLogoSize       = 25.0f;

juce::Typeface::Ptr bodyTypeface (bool bold);

juce::Font logoFont (float px);                         // Blanka
juce::Font headingFont (float px);                      // Saira Condensed Bold, letter-spaced
juce::Font bodyFont (float px, bool bold = false);      // IBM Plex Sans

juce::Path svgPath (const char* svg);                   // parses an SVG path string (24 x 24 grid)
// Duotone icon: soft rounded square in the colour, line drawing on top. `box` is the outer square.
void drawIcon (juce::Graphics&, const char* svg, juce::Rectangle<float> box, juce::Colour);
const juce::Image& noiseTile();                         // fine grain laid over the background

// Icon drawings (24 x 24 grid)
namespace icon
{
    constexpr const char* mouth   = "M2 12c3-4.5 6.5-6 10-3.6 3.5-2.4 7-0.9 10 3.6-3 4.6-6.5 6.6-10 6.6s-7-2-10-6.6z";
    constexpr const char* spike   = "M2 13h5l2-3 2 9 2.5-16 2 10 1.5-3h5";
    constexpr const char* monitor = "M3 12h2l1.5-4 2 8 1.5-5 1 2h2 M14 12l1.5-9 1.5 18 1.5-9h3";
    constexpr const char* detect  = "M10.5 4a6.5 6.5 0 1 0 0.01 0 M15.5 15.5L21 21 M7 10.5h2l1-2.5 1.5 5 1-2.5h1";
    constexpr const char* repair  = "M4 15c2 0 3-6 5-6s2.5 4 3 4 1.5-4 3.5-4 3 6 5 6";
    constexpr const char* sun     = "M12 7.5a4.5 4.5 0 1 0 0.01 0 M12 1.5v2.5 M12 20v2.5 M1.5 12h2.5 M20 12h2.5 M4.6 4.6l1.7 1.7 M17.7 17.7l1.7 1.7 M4.6 19.4l1.7-1.7 M17.7 6.3l1.7-1.7";
    constexpr const char* moon    = "M20.5 14.2A8.6 8.6 0 1 1 9.8 3.5a7 7 0 0 0 10.7 10.7z";
    constexpr const char* output  = "M4 9h4l5-4v14l-5-4H4z M16 9a4 4 0 0 1 0 6 M19 6a8 8 0 0 1 0 12";
}
} // namespace mdcui::theme
