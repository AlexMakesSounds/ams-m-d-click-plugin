#pragma once
#include <array>
#include <functional>
#include <juce_gui_basics/juce_gui_basics.h>
#include "Dsp.h"
#include "Theme.h"

// UI pieces in the ShiftForge style: same colours, LED switches, hardware knobs, rounded boxes.
namespace mdcui
{
// The current colours. One look for all open windows; switched with applyTheme (message thread only).
inline bool lightTheme = false;
inline juce::Colour kBg, kPanel, kInset;
inline juce::Colour kAccent, kAccent2;            // kAccent2: second logo gradient colour
inline juce::Colour kWarn, kText;
inline juce::Colour kLine;                        // grid lines
inline juce::Colour kShadow;

inline void applyTheme (bool light)
{
    using C = juce::Colour;
    lightTheme = light;
    kBg      = C (light ? 0xffe6edf3 : 0xff0b1520);
    kPanel   = C (light ? 0xfffbfdfe : 0xff12212f);
    kInset   = C (light ? 0xffeaf1f6 : 0xff07101a);
    kAccent  = C (light ? 0xff0b7fab : 0xff4cc9f0);
    kAccent2 = C (light ? 0xff0fa58c : 0xff80ffdb);
    kWarn    = C (light ? 0xffd95f02 : 0xfffff700);
    kText    = C (light ? 0xff1b2f3d : 0xffcfe3f2);
    kLine    = light ? C (0xff1b2f3d) : juce::Colours::white;
    kShadow  = light ? C (0xff3a5568).withAlpha (0.45f) : juce::Colours::black;
}
// Secondary text: fainter than kText, but still readable on white.
inline juce::Colour dimText (float alpha) { return kText.withAlpha (lightTheme ? 0.45f + 0.5f * alpha : alpha); }
inline juce::Colour controlFill()         { return lightTheme ? juce::Colour (0xffedf3f7) : kPanel.brighter (0.12f); }

//==============================================================================
// LED switch: dark plate, a small light on the left that glows in the switch colour when on.
class LedToggle : public juce::ToggleButton
{
public:
    bool warnColour = false;      // lights up in the "click" colour instead of the accent colour

    void paintButton (juce::Graphics& g, bool over, bool) override
    {
        const auto r = getLocalBounds().toFloat().reduced (0.5f);
        const bool on = getToggleState();
        const auto onColour = warnColour ? kWarn : kAccent;
        const float rad = juce::jmin (4.0f, r.getHeight() * 0.5f);
        g.setColour (lightTheme ? kInset.darker (over ? 0.06f : 0.0f) : kInset.brighter (over ? 0.12f : 0.0f));
        g.fillRoundedRectangle (r, rad);
        g.setColour (on ? onColour.withAlpha (0.45f) : kText.withAlpha (over ? 0.3f : 0.15f));
        g.drawRoundedRectangle (r, rad, 1.0f);

        const float d = juce::jmax (4.0f, juce::jmin (8.0f, r.getHeight() - 8.0f));
        const auto led = juce::Rectangle<float> (r.getX() + 9.0f, r.getCentreY() - d * 0.5f, d, d);
        if (on)
        {
            g.setColour (onColour.withAlpha (0.18f)); g.fillEllipse (led.expanded (3.5f));
            g.setColour (onColour.withAlpha (0.35f)); g.fillEllipse (led.expanded (1.8f));
            g.setColour (onColour);
        }
        else g.setColour (lightTheme ? kText.withAlpha (0.22f) : onColour.darker (2.5f));
        g.fillEllipse (led);

        g.setColour (on ? kText : dimText (0.55f));
        g.setFont (theme::bodyFont (juce::jmin (12.0f, (r.getHeight() - 2.0f) * 0.5f), true));
        g.drawText (getButtonText(), r.withTrimmedLeft (9.0f + d + 8.0f), juce::Justification::centredLeft);
    }
};

//==============================================================================
// A section box with a tinted title strip, a duotone icon and an optional caption on the right.
class Panel : public juce::Component
{
public:
    juce::String title, caption;
    const char* titleIcon = nullptr;
    std::function<bool()> isGrey;

    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat();
        const float R = theme::kPanelRadius;
        g.setGradientFill (juce::ColourGradient (lightTheme ? kPanel : kPanel.brighter (0.1f), 0.0f, 0.0f, kPanel.darker (lightTheme ? 0.03f : 0.12f), 0.0f, r.getHeight(), false));
        g.fillRoundedRectangle (r, R);

        juce::Path strip;
        strip.addRoundedRectangle (0.0f, 0.0f, r.getWidth(), 36.0f, R, R, true, true, false, false);
        g.setColour (kAccent.withAlpha (0.06f)); g.fillPath (strip);
        g.setColour (kAccent.withAlpha (0.15f)); g.fillRect (0.0f, 35.0f, r.getWidth(), 1.0f);
        g.setColour (kAccent.withAlpha (0.4f));
        g.drawRoundedRectangle (r.reduced (0.5f), R, 1.0f);

        float x = 12.0f;
        if (titleIcon != nullptr) { theme::drawIcon (g, titleIcon, { x, 7.5f, 19.0f, 19.0f }, kAccent.withAlpha (lightTheme ? 1.0f : 0.85f)); x += 25.0f; }
        g.setColour (kAccent.withAlpha (lightTheme ? 1.0f : 0.85f));
        g.setFont (theme::headingFont (12.0f));
        g.drawText (title, juce::Rectangle<float> (x, 8.0f, r.getWidth() - x - 12.0f, 18.0f), juce::Justification::centredLeft);
        if (caption.isNotEmpty())
        {
            g.setColour (dimText (0.5f));
            g.setFont (theme::bodyFont (10.5f));
            g.drawText (caption, juce::Rectangle<float> (x, 8.0f, r.getWidth() - x - 14.0f, 18.0f), juce::Justification::centredRight);
        }
    }

    void paintOverChildren (juce::Graphics& g) override
    {
        if (isGrey && isGrey())
        {
            g.setColour (juce::Colour (lightTheme ? 0xffd3dbe1 : 0xff2a2c32).withAlpha (0.7f));
            g.fillRoundedRectangle (getLocalBounds().toFloat().withTrimmedTop (36.0f), theme::kPanelRadius - 2.0f);
        }
    }
};

//==============================================================================
class Look : public juce::LookAndFeel_V4
{
public:
    // menus and tooltips, which are windows of their own
    void applyColours()
    {
        setColour (juce::PopupMenu::backgroundColourId, lightTheme ? kPanel : kPanel.brighter (0.05f));
        setColour (juce::PopupMenu::textColourId, kText);
        setColour (juce::PopupMenu::highlightedBackgroundColourId, kAccent.withAlpha (0.25f));
        setColour (juce::PopupMenu::highlightedTextColourId, kText);
        setColour (juce::TooltipWindow::backgroundColourId, lightTheme ? juce::Colours::white : kInset);
        setColour (juce::TooltipWindow::textColourId, kText);
        setColour (juce::TooltipWindow::outlineColourId, kAccent.withAlpha (0.4f));
        setColour (juce::TextEditor::textColourId, kText);
        setColour (juce::TextEditor::backgroundColourId, kInset);
        setColour (juce::TextEditor::highlightColourId, kAccent.withAlpha (0.35f));
        setColour (juce::TextEditor::highlightedTextColourId, kText);
        setColour (juce::CaretComponent::caretColourId, kAccent);
    }

    void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float a0, float a1, juce::Slider& s) override
    {
        const auto b = juce::Rectangle<float> ((float) x, (float) y, (float) w, (float) h).reduced (1.0f);
        const float radius = std::min (b.getWidth(), b.getHeight()) * 0.5f;
        const auto c = b.getCentre();
        const float alpha = s.isEnabled() ? 1.0f : 0.35f;
        const float arcR = radius - 8.0f, lw = 3.0f;

        g.setColour (kText.withAlpha (0.3f * alpha));
        for (int i = 0; i < 11; ++i)
        {
            const float a = a0 + (a1 - a0) * (float) i / 10.0f, t0 = arcR + lw * 0.5f + 1.5f, t1 = t0 + 3.5f;
            g.drawLine (c.x + t0 * std::sin (a), c.y - t0 * std::cos (a), c.x + t1 * std::sin (a), c.y - t1 * std::cos (a), 1.3f);
        }

        juce::Path track;
        track.addCentredArc (c.x, c.y, arcR, arcR, 0.0f, a0, a1, true);
        g.setColour ((lightTheme ? juce::Colour (0xffcbd8e1) : kInset.brighter (0.3f)).withAlpha (alpha));
        g.strokePath (track, juce::PathStrokeType (lw, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        const float angle = a0 + pos * (a1 - a0);
        if (angle - a0 > 0.01f)
        {
            juce::Path v;
            v.addCentredArc (c.x, c.y, arcR, arcR, 0.0f, a0, angle, true);
            g.setColour (s.findColour (juce::Slider::rotarySliderFillColourId).withAlpha (alpha));
            g.strokePath (v, juce::PathStrokeType (lw, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        // hardware cap: shadow, shaded outer skirt, flat centre, accent pointer
        const float br = arcR - lw - 2.0f;
        const auto body = lightTheme ? juce::Colour (0xfff3f7fa) : kPanel;
        juce::Path cap;
        cap.addEllipse (c.x - br, c.y - br, br * 2.0f, br * 2.0f);
        juce::DropShadow (kShadow.withMultipliedAlpha (0.6f * alpha), 5, { 0, 3 }).drawForPath (g, cap);
        g.setGradientFill (juce::ColourGradient (body.brighter (0.25f).withAlpha (alpha), c.x, c.y - br,
                                                 body.darker (lightTheme ? 0.16f : 0.35f).withAlpha (alpha), c.x, c.y + br, false));
        g.fillPath (cap);
        g.setColour (kShadow.withMultipliedAlpha (0.4f * alpha));
        g.strokePath (cap, juce::PathStrokeType (1.0f));
        const float inner = br * 0.72f;
        g.setColour (body.withAlpha (alpha));
        g.fillEllipse (c.x - inner, c.y - inner, inner * 2.0f, inner * 2.0f);
        juce::Path ptr;
        ptr.startNewSubPath (c.x + br * 0.45f * std::sin (angle), c.y - br * 0.45f * std::cos (angle));
        ptr.lineTo (c.x + br * 0.95f * std::sin (angle), c.y - br * 0.95f * std::cos (angle));
        g.setColour (kAccent.withAlpha (alpha));
        g.strokePath (ptr, juce::PathStrokeType (2.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    juce::Typeface::Ptr getTypefaceForFont (const juce::Font& f) override
    {
        if (f.getTypefaceName() == juce::Font::getDefaultSansSerifFontName())
            return theme::bodyTypeface (f.isBold() || f.getTypefaceStyle().containsIgnoreCase ("bold"));
        return LookAndFeel_V4::getTypefaceForFont (f);
    }

    juce::Label* createSliderTextBox (juce::Slider& s) override
    {
        auto* l = LookAndFeel_V4::createSliderTextBox (s);
        l->setFont (theme::bodyFont (12.5f));
        return l;
    }

    void drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box) override
    {
        const auto r = juce::Rectangle<float> (0.0f, 0.0f, (float) w, (float) h);
        g.setColour (box.findColour (juce::ComboBox::backgroundColourId));
        g.fillRect (r);
        g.setColour (box.findColour (juce::ComboBox::outlineColourId));
        g.drawRect (r.reduced (0.5f), 1.0f);
        const float aw = (float) h * 0.35f, ax = (float) w - (float) h * 0.3f - aw, cy = (float) h * 0.5f;
        juce::Path arrow;
        arrow.startNewSubPath (ax + aw * 0.1f, cy - 2.0f);
        arrow.lineTo (ax + aw * 0.5f, cy + 2.0f);
        arrow.lineTo (ax + aw * 0.9f, cy - 2.0f);
        g.setColour (box.findColour (juce::ComboBox::arrowColourId));
        g.strokePath (arrow, juce::PathStrokeType (1.6f));
    }
    juce::Font getComboBoxFont (juce::ComboBox& b) override { return theme::bodyFont (juce::jmin (13.0f, (float) b.getHeight() * 0.52f)); }
    void positionComboBoxText (juce::ComboBox& box, juce::Label& label) override
    {
        label.setBounds (1, 1, box.getWidth() - juce::roundToInt ((float) box.getHeight() * 0.9f), box.getHeight() - 2);
        label.setFont (getComboBoxFont (box));
    }
};

//==============================================================================
// Scrolling picture of the last ~6 seconds: the voice (blue, in dB) and every repaired click (yellow; orange in the light look).
class ClickMonitor : public juce::Component
{
public:
    explicit ClickMonitor (mdc::DisplayFifo& f) : fifo (f) { readPos = fifo.writePos.load(); }

    // pulls new entries from the audio thread; returns true when something changed
    bool pull()
    {
        const uint32_t w = fifo.writePos.load (std::memory_order_acquire);
        if (w - readPos > (uint32_t) mdc::DisplayFifo::kSize) readPos = w - (uint32_t) mdc::DisplayFifo::kSize;
        bool any = false;
        while (readPos != w)
        {
            const auto& e = fifo.data[readPos % mdc::DisplayFifo::kSize];
            acc.peakIn = std::max (acc.peakIn, e.peakIn);
            acc.peakRemoved = std::max (acc.peakRemoved, e.peakRemoved);
            acc.click |= e.click;
            if (++accN >= kPerColumn)
            {
                cols[(size_t) colPos] = acc;
                colPos = (colPos + 1) % kCols;
                acc = {}; accN = 0;
                any = true;
            }
            ++readPos;
        }
        if (any) repaint();
        return any;
    }

    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat();
        g.setColour (kInset);
        g.fillRoundedRectangle (r, 6.0f);
        auto a = r.reduced (8.0f, 8.0f);
        const auto labels = a.removeFromRight (40.0f);
        a.removeFromRight (4.0f);
        const float mid = a.getCentreY(), half = a.getHeight() * 0.5f;

        // dB grid: 0, -12, -24, -36 dB
        g.setFont (theme::bodyFont (9.5f));
        for (int db = 0; db >= -36; db -= 12)
        {
            const float yy = half * toLevel (juce::Decibels::decibelsToGain ((float) db));
            g.setColour (kLine.withAlpha (db == 0 ? 0.10f : 0.06f));
            g.drawHorizontalLine ((int) (mid - yy), a.getX(), a.getRight());
            g.drawHorizontalLine ((int) (mid + yy), a.getX(), a.getRight());
            g.setColour (dimText (0.3f));
            g.drawText (juce::String (db) + " dB", juce::Rectangle<float> (labels.getX(), mid - yy - 6.0f, labels.getWidth(), 11.0f), juce::Justification::right);
        }
        g.setColour (kLine.withAlpha (0.14f));
        g.drawHorizontalLine ((int) mid, a.getX(), a.getRight());

        const int n = juce::jmin (kCols, (int) a.getWidth());
        const float dx = a.getWidth() / (float) n;
        juce::Path voice;
        for (int i = 0; i < n; ++i)
        {
            const auto& c = cols[(size_t) ((colPos - n + i + 2 * kCols) % kCols)];
            const float x = a.getX() + (float) i * dx;
            const float h = half * toLevel (c.peakIn);
            if (h > 0.4f) voice.addRectangle (x, mid - h, juce::jmax (1.0f, dx - 0.2f), 2.0f * h);
        }
        g.setGradientFill (juce::ColourGradient (kAccent.withAlpha (0.75f), 0.0f, a.getY(), kAccent.withAlpha (0.35f), 0.0f, mid, true));
        g.fillPath (voice);

        // repaired clicks: yellow bar for what was taken out, plus a marker on top
        for (int i = 0; i < n; ++i)
        {
            const auto& c = cols[(size_t) ((colPos - n + i + 2 * kCols) % kCols)];
            if (! c.click) continue;
            const float x = a.getX() + (float) i * dx;
            const float h = juce::jmax (3.0f, half * toLevel (c.peakRemoved));
            g.setColour (kWarn.withAlpha (0.18f));
            g.fillRect (x - 2.0f, a.getY(), dx + 4.0f, a.getHeight());
            g.setColour (kWarn);
            g.fillRect (x, mid - h, juce::jmax (1.5f, dx), 2.0f * h);
            juce::Path tri;
            tri.addTriangle (x + dx * 0.5f - 4.0f, a.getY() - 2.0f, x + dx * 0.5f + 4.0f, a.getY() - 2.0f, x + dx * 0.5f, a.getY() + 5.0f);
            g.fillPath (tri);
        }

    }

private:
    // peak level -> 0..1 height on a -48..0 dB scale
    static float toLevel (float peak)
    {
        const float db = juce::Decibels::gainToDecibels (peak, -100.0f);
        return juce::jlimit (0.0f, 1.0f, (db + 48.0f) / 48.0f);
    }

    static constexpr int kCols = 900, kPerColumn = 3;     // 3 entries (~8 ms) per column: ~7 s across
    mdc::DisplayFifo& fifo;
    uint32_t readPos = 0;
    std::array<mdc::DisplayFifo::Entry, kCols> cols {};
    mdc::DisplayFifo::Entry acc {};
    int colPos = 0, accN = 0;
};
//==============================================================================
// Counter column next to the monitor: clicks removed and the plugin's latency.
class StatsView : public juce::Component
{
public:
    uint32_t clicks = 0;
    double latencyMs = 0.0;
    int latencySamples = -1;

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        g.setColour (kInset);
        g.fillRoundedRectangle (r, 6.0f);
        r.reduce (8.0f, 10.0f);
        g.setColour (dimText (0.55f));
        g.setFont (theme::headingFont (11.0f));
        g.drawText ("CLICKS REMOVED", r.removeFromTop (16.0f), juce::Justification::centred);
        g.setColour (kWarn);
        g.setFont (theme::headingFont (34.0f));
        g.drawText (juce::String (clicks), r.removeFromTop (42.0f), juce::Justification::centred);
        r.removeFromTop (4.0f);
        g.setColour (dimText (0.55f));
        g.setFont (theme::headingFont (11.0f));
        g.drawText ("LATENCY", r.removeFromTop (16.0f), juce::Justification::centred);
        g.setColour (kAccent);
        g.setFont (theme::bodyFont (13.0f, true));
        g.drawText (juce::String (latencyMs, 1) + " ms  (" + juce::String (juce::jmax (0, latencySamples)) + " smp)",
                    r.removeFromTop (18.0f), juce::Justification::centred);
    }
};

//==============================================================================
// Sun / moon button in the header: switches between the dark and the light look.
class ThemeButton : public juce::Button
{
public:
    ThemeButton() : juce::Button ("Light / dark look") {}
    void paintButton (juce::Graphics& g, bool over, bool) override
    {
        const auto r = getLocalBounds().toFloat();
        g.setColour (controlFill()); g.fillRect (r);
        g.setColour (kAccent.withAlpha (over ? 0.8f : 0.35f)); g.drawRect (r.reduced (0.5f), 1.0f);
        auto p = theme::svgPath (lightTheme ? theme::icon::moon : theme::icon::sun);
        const float s = juce::jmin (r.getWidth(), r.getHeight()) * 0.66f / 24.0f;
        p.applyTransform (juce::AffineTransform::translation (-12.0f, -12.0f).scaled (s).translated (r.getCentreX(), r.getCentreY()));
        g.setColour (kAccent);
        g.strokePath (p, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
};
} // namespace mdcui
