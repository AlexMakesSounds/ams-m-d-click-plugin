#include "PluginEditor.h"

using namespace juce;
using namespace mdcui;

//==============================================================================
MainPanel::Knob& MainPanel::addKnob (Panel& parent, const String& id, const String& text, const String& tip)
{
    auto k = std::make_unique<Knob>();
    k->slider.setSliderStyle (Slider::RotaryHorizontalVerticalDrag);
    k->slider.setTextBoxStyle (Slider::TextBoxBelow, false, 74, 16);
    k->slider.setColour (Slider::textBoxOutlineColourId, Colours::transparentBlack);
    k->slider.setTooltip (tip);
    k->label.setText (text, dontSendNotification);
    k->label.setJustificationType (Justification::centred);
    k->label.setFont (theme::headingFont (12.0f));
    k->label.setInterceptsMouseClicks (false, false);
    k->att = std::make_unique<SliderAtt> (processor.apvts, id, k->slider);
    parent.addAndMakeVisible (k->slider);
    parent.addAndMakeVisible (k->label);
    knobs.push_back (std::move (k));
    return *knobs.back();
}

MainPanel::Toggle& MainPanel::addToggle (Panel& parent, const String& id, const String& text, const String& hint, bool warnColour)
{
    auto t = std::make_unique<Toggle>();
    t->button.setButtonText (text);
    t->button.warnColour = warnColour;
    t->button.setTooltip (hint);
    t->hint.setText (hint, dontSendNotification);
    t->hint.setFont (theme::bodyFont (10.5f));
    t->hint.setInterceptsMouseClicks (false, false);
    t->att = std::make_unique<ButtonAtt> (processor.apvts, id, t->button);
    parent.addAndMakeVisible (t->button);
    parent.addAndMakeVisible (t->hint);
    toggles.push_back (std::move (t));
    return *toggles.back();
}

MainPanel::MainPanel (MDClickProcessor& p) : processor (p), monitor (p.engine.display)
{
    setLookAndFeel (&look);
    logoWidth = GlyphArrangement::getStringWidth (theme::logoFont (theme::kLogoSize), kLogoText);

    monitorPanel.title = "CLICK MONITOR";  monitorPanel.titleIcon = theme::icon::monitor;
    detectPanel.title  = "DETECTION";      detectPanel.titleIcon  = theme::icon::detect;
    repairPanel.title  = "REPAIR";         repairPanel.titleIcon  = theme::icon::repair;
    outputPanel.title  = "OUTPUT";         outputPanel.titleIcon  = theme::icon::output;
    for (auto* pn : { &monitorPanel, &detectPanel, &repairPanel, &outputPanel })
    {
        pn->isGrey = [this] { return lastBypass; };
        addAndMakeVisible (pn);
    }
    outputPanel.isGrey = nullptr;
    monitorPanel.addAndMakeVisible (monitor);

    sens  = &addKnob (detectPanel, "sensitivity", "SENSITIVITY",
                      "How easily a sound counts as a click. Raise it until the clicks go; if consonants start to dull, lower it");
    freq  = &addKnob (detectPanel, "frequency", "FREQUENCY",
                      "Where the detector listens. Lower (1-2 kHz) catches darker lip smacks, higher (4-8 kHz) only sharp ticks");
    widen = &addKnob (repairPanel, "widening", "WIDENING",
                      "Repairs a little more audio around each click, for clicks with a soft start or tail");
    red   = &addKnob (repairPanel, "reduction", "REDUCTION",
                      "How much of each click is taken out. 100 % removes it completely");

    listen = &addToggle (outputPanel, "listen", "LISTEN CLICKS", "Hear only what is removed", true);
    link   = &addToggle (outputPanel, "link", "STEREO LINK", "One detector for both sides", false);
    bypass = &addToggle (outputPanel, "bypass", "BYPASS", "Original sound, same delay", true);

    resetButton.setTooltip ("Start counting removed clicks from zero");
    resetButton.onClick = [this] { countBase = processor.engine.clicksRepaired.load(); lastShown = ~0u; };
    monitorPanel.addAndMakeVisible (stats);
    stats.addAndMakeVisible (resetButton);

    // header: factory presets and window size
    for (int i = 0; i < processor.getNumPrograms(); ++i) presetBox.addItem (processor.getProgramName (i), i + 1);
    presetBox.onChange = [this] { if (presetBox.getSelectedId() > 0) processor.setCurrentProgram (presetBox.getSelectedId() - 1); };
    presetBox.setTooltip ("Starting points. Every knob can be changed afterwards");
    for (int i = 0; i < kNumScales; ++i) scaleBox.addItem (String (roundToInt (scaleStep (i) * 100.0f)) + "%", i + 1);
    scaleBox.setTooltip ("Window size; you can also drag the bottom-right corner");
    scaleBox.onChange = [this] { if (onScale && scaleBox.getSelectedId() > 0) onScale (scaleStep (scaleBox.getSelectedId() - 1)); };
    themeButton.setTooltip ("Switch between the dark and the light look");
    themeButton.onClick = [this] { if (onTheme) onTheme(); };
    for (auto* b : std::initializer_list<Component*> { &presetBox, &scaleBox, &themeButton }) addAndMakeVisible (b);
    for (auto* l : { &presetLabel, &scaleLabel }) { l->setFont (theme::bodyFont (12.5f)); addAndMakeVisible (l); }
    applyColours();

    countBase = processor.engine.clicksRepaired.load();
    setSize (kBaseW, kBaseH);
    timerCallback();
    startTimerHz (30);
}

void MainPanel::applyColours()
{
    look.applyColours();
    monitorPanel.caption = String ("blue: voice    ") + (lightTheme ? "orange" : "yellow") + ": clicks removed    last 7 seconds";
    for (auto& k : knobs)
    {
        k->slider.setColour (Slider::rotarySliderFillColourId, kAccent);
        k->slider.setColour (Slider::thumbColourId, kAccent);
        k->slider.setColour (Slider::textBoxTextColourId, kText);
        k->label.setColour (Label::textColourId, dimText (0.75f));
    }
    for (auto& t : toggles) t->hint.setColour (Label::textColourId, dimText (0.45f));
    resetButton.setColour (TextButton::buttonColourId, controlFill());
    resetButton.setColour (TextButton::textColourOffId, kText);
    resetButton.setColour (ComboBox::outlineColourId, kText.withAlpha (0.4f));
    for (auto* b : { &presetBox, &scaleBox })
    {
        b->setColour (ComboBox::backgroundColourId, controlFill());
        b->setColour (ComboBox::textColourId, kText);
        b->setColour (ComboBox::outlineColourId, kAccent.withAlpha (0.35f));
        b->setColour (ComboBox::arrowColourId, kAccent);
    }
    for (auto* l : { &presetLabel, &scaleLabel }) l->setColour (Label::textColourId, kText);
    sendLookAndFeelChange();
    repaint();
}

void MainPanel::setScaleDisplay (float scale)
{
    int best = 0;
    for (int i = 1; i < kNumScales; ++i)
        if (std::abs (scaleStep (i) - scale) < std::abs (scaleStep (best) - scale)) best = i;
    scaleBox.setSelectedId (std::abs (scaleStep (best) - scale) < 0.02f ? best + 1 : 0, dontSendNotification);
    if (scaleBox.getSelectedId() == 0) scaleBox.setText (String (roundToInt (scale * 100.0f)) + "%", dontSendNotification);
}

void MainPanel::timerCallback()
{
    monitor.pull();
    const uint32_t shown = processor.engine.clicksRepaired.load() - countBase;
    const int lat = processor.getLatencySamples();
    if (shown != lastShown || lat != stats.latencySamples)
    {
        lastShown = shown;
        stats.clicks = shown;
        stats.latencySamples = lat;
        stats.latencyMs = processor.getLatencyMs();
        stats.repaint();
    }
    if (processor.programVersion.load() != lastProgramVersion)
    {
        lastProgramVersion = processor.programVersion.load();
        presetBox.setSelectedId (processor.getCurrentProgram() + 1, dontSendNotification);
    }
    const bool byp = processor.apvts.getRawParameterValue ("bypass")->load() > 0.5f;
    if (byp != lastBypass)
    {
        lastBypass = byp;
        for (auto* pn : { &monitorPanel, &detectPanel, &repairPanel }) pn->repaint();
    }
}

//==============================================================================
void MainPanel::paint (Graphics& g)
{
    g.fillAll (kBg);
    g.setTiledImageFill (theme::noiseTile(), 0, 0, 1.0f);
    g.fillAll();

    const DropShadow shadow (kShadow.withMultipliedAlpha (0.5f), 12, { 0, 3 });
    for (auto* pn : { &monitorPanel, &detectPanel, &repairPanel, &outputPanel })
    {
        Path box;
        box.addRoundedRectangle (pn->getBounds().toFloat(), theme::kPanelRadius);
        shadow.drawForPath (g, box);
    }

    // logo: mouth emblem with a click spike, gradient name, outlined version badge
    auto mouth = theme::svgPath (theme::icon::mouth);
    mouth.applyTransform (AffineTransform::scale (28.0f / 24.0f).translated (16.0f, 13.0f));
    g.setColour (kAccent);
    g.fillPath (mouth);
    auto spike = theme::svgPath (theme::icon::spike);
    spike.applyTransform (AffineTransform::scale (28.0f / 24.0f).translated (16.0f, 13.0f));
    g.setColour (kBg);
    g.strokePath (spike, PathStrokeType (2.4f, PathStrokeType::curved, PathStrokeType::rounded));

    const float lx = (float) kLogoX;
    g.setGradientFill (ColourGradient (kAccent, lx, 0.0f, kAccent2, lx + logoWidth, 0.0f, false));
    g.setFont (theme::logoFont (theme::kLogoSize));
    g.drawText (kLogoText, Rectangle<float> (lx, 12.0f, logoWidth + 6.0f, 30.0f), Justification::centredLeft, false);

    const auto badge = versionBadge();
    g.setColour (kAccent.withAlpha (0.6f));
    g.drawRoundedRectangle (badge.reduced (0.5f), 8.0f, 1.0f);
    g.setColour (kAccent);
    g.setFont (theme::bodyFont (11.0f));
    g.drawText (kVersionText, badge, Justification::centred);

    g.setColour (dimText (0.45f));
    g.setFont (theme::bodyFont (11.5f));
    g.drawText ("MOUTH DE-CLICK", Rectangle<float> (badge.getRight() + 12.0f, 18.0f, 140.0f, 18.0f), Justification::centredLeft);
}

Rectangle<float> MainPanel::versionBadge() const
{
    const float w = GlyphArrangement::getStringWidth (theme::bodyFont (11.0f), kVersionText) + 12.0f;
    return { (float) kLogoX + logoWidth + 8.0f, 20.0f, w, 16.0f };
}

void MainPanel::placeKnobs (Rectangle<int> r, std::initializer_list<Knob*> ks)
{
    const int cell = r.getWidth() / (int) ks.size();
    int i = 0;
    for (auto* k : ks)
    {
        const auto c = Rectangle<int> (r.getX() + i * cell, r.getY(), cell, r.getHeight());
        k->label.setBounds (c.getX(), c.getY(), c.getWidth(), 16);
        const int sz = jmin (c.getWidth() - 10, c.getHeight() - 18);
        k->slider.setBounds (c.withTrimmedTop (18).withSizeKeepingCentre (jmax (sz, 80), c.getHeight() - 18));
        ++i;
    }
}

void MainPanel::resized()
{
    auto area = getLocalBounds().reduced (kMargin, 0);
    auto header = area.removeFromTop (52).withTrimmedTop (10).withTrimmedBottom (8);
    themeButton.setBounds (header.removeFromRight (30).reduced (0, 2));
    header.removeFromRight (8);
    scaleBox.setBounds (header.removeFromRight (76).reduced (0, 2));
    scaleLabel.setBounds (header.removeFromRight (44));
    header.removeFromRight (10);
    presetBox.setBounds (header.removeFromRight (180).reduced (0, 2));
    presetLabel.setBounds (header.removeFromRight (50));

    area.removeFromTop (4);
    monitorPanel.setBounds (area.removeFromTop (200));
    area.removeFromTop (12);
    auto row = area.removeFromTop (getHeight() - kMargin - area.getY());
    const int gap = 12, w = (row.getWidth() - 2 * gap - 236) / 2;
    detectPanel.setBounds (row.removeFromLeft (w)); row.removeFromLeft (gap);
    repairPanel.setBounds (row.removeFromLeft (w)); row.removeFromLeft (gap);
    outputPanel.setBounds (row);

    // monitor: display on the left, counter column on the right
    {
        auto r = monitorPanel.getLocalBounds().reduced (10, 0).withTrimmedTop (44).withTrimmedBottom (10);
        stats.setBounds (r.removeFromRight (150));
        r.removeFromRight (10);
        monitor.setBounds (r);
        resetButton.setBounds (30, stats.getHeight() - 32, 90, 22);
    }
    placeKnobs (detectPanel.getLocalBounds().reduced (8, 0).withTrimmedTop (44).withTrimmedBottom (10), { sens, freq });
    placeKnobs (repairPanel.getLocalBounds().reduced (8, 0).withTrimmedTop (44).withTrimmedBottom (10), { widen, red });

    auto o = outputPanel.getLocalBounds().reduced (14, 0).withTrimmedTop (48);
    for (auto* t : { listen, link, bypass })
    {
        auto line = o.removeFromTop (44);
        t->button.setBounds (line.removeFromTop (28));
        t->hint.setBounds (line.withTrimmedLeft (2));
    }
}

//==============================================================================
float MDClickEditor::readTheme (UiSettings& s)
{
    s.reload();
    applyTheme (s.isLight());
    return 1.0f;
}

MDClickEditor::MDClickEditor (MDClickProcessor& p)
    : AudioProcessorEditor (&p), mdc (p), themeReady (readTheme (*settings)), panel (p)
{
    shownLight = lightTheme;
    addAndMakeVisible (panel);
    panel.onScale = [this] (float s)
    {
        setScale (s);
        settings->setScale (mdc.uiScale.load());
        settings->save();
    };
    panel.onTheme = [this] { settings->setLight (! settings->isLight()); showTheme(); };

    // Setting the limits makes JUCE resize the window to the smallest allowed size at once. Nothing may be
    // stored until the real size has been set below (this used to reset every window to 50 %).
    setResizable (true, true);
    setResizeLimits (roundToInt ((float) MainPanel::kBaseW * MainPanel::kMinScale), roundToInt ((float) MainPanel::kBaseH * MainPanel::kMinScale),
                     roundToInt ((float) MainPanel::kBaseW * MainPanel::kMaxScale), roundToInt ((float) MainPanel::kBaseH * MainPanel::kMaxScale));
    getConstrainer()->setFixedAspectRatio ((double) MainPanel::kBaseW / (double) MainPanel::kBaseH);
    lastStateVersion = mdc.stateVersion.load();
    ready = true;
    setScale (mdc.uiScale.load() > 0.0f ? mdc.uiScale.load() : settings->getScale());
    startTimerHz (10);
}

MDClickEditor::~MDClickEditor()
{
    stopTimer();
    settings->save();
}

void MDClickEditor::setScale (float s)
{
    s = jlimit (MainPanel::kMinScale, MainPanel::kMaxScale, s);
    setSize (roundToInt ((float) MainPanel::kBaseW * s), roundToInt ((float) MainPanel::kBaseH * s));
}

void MDClickEditor::showTheme()
{
    applyTheme (settings->isLight());
    shownLight = lightTheme;
    panel.applyColours();
    repaint();
}

void MDClickEditor::timerCallback()
{
    // the look was switched in another M-D-Click window
    if (settings->isLight() != shownLight) showTheme();
    // the DAW loaded a session or its own preset while the window was already open
    if (mdc.stateVersion.load() != lastStateVersion)
    {
        lastStateVersion = mdc.stateVersion.load();
        if (mdc.restoredScale.load() > 0.0f) setScale (mdc.restoredScale.load());
    }
}

void MDClickEditor::paint (Graphics& g) { g.fillAll (kBg); }

void MDClickEditor::resized()
{
    const float s = (float) getWidth() / (float) MainPanel::kBaseW;
    panel.setTransform (AffineTransform::scale (s));
    panel.setBounds (0, 0, MainPanel::kBaseW, MainPanel::kBaseH);
    panel.setScaleDisplay (s);
    if (! ready) return;
    mdc.uiScale = s;
    if (isMouseButtonDownAnywhere()) settings->setScale (s);      // dragged by the corner: new windows follow
}
