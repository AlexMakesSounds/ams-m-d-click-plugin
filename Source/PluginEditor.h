#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include "PluginProcessor.h"
#include "UiComponents.h"

// The whole UI is laid out at a fixed base size; the editor scales it (50 % .. 200 %), like ShiftForge.
class MainPanel : public juce::Component, private juce::Timer
{
public:
    static constexpr int kBaseW = 880, kBaseH = 470;
    static constexpr float kMinScale = 0.5f, kMaxScale = 2.0f;
    static constexpr int kNumScales = 7;
    static float scaleStep (int i) { static const float s[kNumScales] = { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 1.75f, 2.0f }; return s[juce::jlimit (0, kNumScales - 1, i)]; }
    static constexpr int kMargin = 14;

    explicit MainPanel (MDClickProcessor&);
    ~MainPanel() override { stopTimer(); setLookAndFeel (nullptr); }

    void paint (juce::Graphics&) override;
    void resized() override;

    void setScaleDisplay (float scale);
    std::function<void (float)> onScale;
    void refresh() { timerCallback(); }        // used by the snapshot tool

private:
    using SliderAtt = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAtt = juce::AudioProcessorValueTreeState::ButtonAttachment;
    struct Knob   { juce::Slider slider; juce::Label label; std::unique_ptr<SliderAtt> att; };
    struct Toggle { mdcui::LedToggle button; juce::Label hint; std::unique_ptr<ButtonAtt> att; };

    Knob& addKnob (mdcui::Panel&, const juce::String& id, const juce::String& text, const juce::String& tip);
    Toggle& addToggle (mdcui::Panel&, const juce::String& id, const juce::String& text, const juce::String& hint, juce::Colour);
    void placeKnobs (juce::Rectangle<int> r, std::initializer_list<Knob*>);
    void timerCallback() override;
    juce::Rectangle<float> versionBadge() const;

    static constexpr int kLogoX = 52;
    static constexpr const char* kLogoText = "AMS M-D-CLICK";
    static constexpr const char* kVersionText = "v0.1";
    float logoWidth = 200.0f;

    MDClickProcessor& processor;
    mdcui::Look look;
    mdcui::Panel monitorPanel, detectPanel, repairPanel, outputPanel;
    mdcui::ClickMonitor monitor;
    std::vector<std::unique_ptr<Knob>> knobs;
    std::vector<std::unique_ptr<Toggle>> toggles;
    Knob *sens = nullptr, *freq = nullptr, *widen = nullptr, *red = nullptr;
    Toggle *listen = nullptr, *link = nullptr, *bypass = nullptr;

    juce::ComboBox presetBox, scaleBox;
    juce::Label presetLabel { {}, "Preset" }, scaleLabel { {}, "Scale" };
    juce::TextButton resetButton { "Reset" };
    juce::TooltipWindow tooltipWindow { this, 600 };

    mdcui::StatsView stats;
    uint32_t countBase = 0, lastShown = ~0u;
    int lastProgramVersion = -1;
    bool lastBypass = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainPanel)
};

class MDClickEditor : public juce::AudioProcessorEditor
{
public:
    explicit MDClickEditor (MDClickProcessor&);
    void paint (juce::Graphics&) override;
    void resized() override;
    MainPanel& getPanel() { return panel; }

private:
    MDClickProcessor& mdc;
    MainPanel panel;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MDClickEditor)
};
