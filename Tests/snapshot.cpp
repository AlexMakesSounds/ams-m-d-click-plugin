// Loads the real plugin offline, plays a synthetic voice-over take with mouth clicks through it,
// and saves a picture of its window:   ./mdc_snapshot out.png [scale] [light]
// Also checks the plugin itself: latency reported to the host, processing cost per block, state save/load.
#include <chrono>
#include <juce_audio_utils/juce_audio_utils.h>
#include "../Source/PluginProcessor.h"
#include "../Source/PluginEditor.h"
#include "TestSignals.h"

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    const juce::String outPath = argc > 1 ? juce::String (argv[1]) : "mdclick.png";
    const float scale = argc > 2 ? (float) std::atof (argv[2]) : 1.0f;

    juce::SharedResourcePointer<UiSettings> settings;
    int fails = 0;
    auto expect = [&fails] (const char* what, float got, float want)
    {
        const bool ok = std::abs (got - want) < 0.01f;
        std::printf ("%s  %-58s %.0f %%\n", ok ? "ok  " : "FAIL", what, 100.0 * (double) got);
        if (! ok) ++fails;
    };
    {
        // window size: the default, kept on reopening, in new instances and in saved sessions
        const float userScale = settings->getScale(); const bool userLight = settings->isLight();
        settings->setScale (UiSettings::kDefaultScale); settings->save();
        auto widthOf = [] (juce::AudioProcessorEditor& e) { return (float) e.getWidth() / (float) MainPanel::kBaseW; };
        auto open = [] (MDClickProcessor& p) { return std::unique_ptr<juce::AudioProcessorEditor> (p.createEditor()); };
        auto choose = [] (juce::AudioProcessorEditor& e, float s) { dynamic_cast<MDClickEditor&> (e).getPanel().onScale (s); };
        MDClickProcessor a;
        { auto e = open (a); expect ("first window", widthOf (*e), 0.75f); }
        { auto e = open (a); expect ("same instance, reopened", widthOf (*e), 0.75f); choose (*e, 1.25f); expect ("user picks 125 %", widthOf (*e), 1.25f); }
        { auto e = open (a); expect ("same instance, reopened after the choice", widthOf (*e), 1.25f); }
        MDClickProcessor b;
        { auto e = open (b); expect ("new instance follows the choice", widthOf (*e), 1.25f); choose (*e, 1.0f); }
        juce::MemoryBlock session; a.getStateInformation (session);
        MDClickProcessor c; c.setStateInformation (session.getData(), (int) session.getSize());
        { auto e = open (c); expect ("session reloaded: instance keeps its own size", widthOf (*e), 1.25f); }
        juce::ValueTree old (a.apvts.copyState()); old.removeProperty ("windowScale", nullptr); old.setProperty ("uiScale", 0.5, nullptr);
        juce::MemoryBlock v01; if (auto xml = old.createXml()) juce::AudioProcessor::copyXmlToBinary (*xml, v01);
        MDClickProcessor d; d.setStateInformation (v01.getData(), (int) v01.getSize());
        { auto e = open (d); expect ("v0.1 session (wrong 50 % inside) uses the preference", widthOf (*e), 1.0f); }
        settings->setScale (userScale); settings->setLight (userLight);
    }
    const bool userLight = settings->isLight();
    if (argc > 3) settings->setLight (juce::String (argv[3]) == "light");

    auto proc = std::make_unique<MDClickProcessor>();
    const int fs = 48000, block = 128;
    proc->setPlayConfigDetails (2, 2, fs, block);
    proc->prepareToPlay (fs, block);
    std::printf ("latency reported to host: %d samples (%.2f ms)\n", proc->getLatencySamples(), proc->getLatencyMs());

    std::unique_ptr<juce::AudioProcessorEditor> ed (proc->createEditor());
    auto* editor = dynamic_cast<MDClickEditor*> (ed.get());

    // 7 seconds of voice with clicks; the monitor shows the last ~7 s
    auto voice = mdctest::makeVoice (fs, 7.5, 21);
    mdctest::addClicks (voice, fs, 33, 22);
    juce::AudioBuffer<float> buf (2, block);
    juce::MidiBuffer midi;
    double worst = 0.0, total = 0.0;
    int blocks = 0;
    for (int i = 0; i + block <= (int) voice.size(); i += block)
    {
        for (int c = 0; c < 2; ++c) buf.copyFrom (c, 0, voice.data() + i, block);
        const auto t0 = std::chrono::high_resolution_clock::now();
        proc->processBlock (buf, midi);
        const double us = std::chrono::duration<double, std::micro> (std::chrono::high_resolution_clock::now() - t0).count();
        worst = std::max (worst, us); total += us; ++blocks;
        if (blocks % 16 == 0) editor->getPanel().refresh();     // the editor's 30 Hz timer, by hand
    }
    editor->getPanel().refresh();
    const double budget = 1e6 * block / fs;
    std::printf ("stereo, %d-sample blocks: average %.1f us, worst %.1f us of a %.0f us budget (average CPU %.2f %% of one core)\n",
                 block, total / blocks, worst, budget, 100.0 * (total / blocks) / budget);
    std::printf ("clicks removed: %u\n", proc->engine.clicksRepaired.load());

    // state round trip
    juce::MemoryBlock state;
    proc->getStateInformation (state);
    proc->setStateInformation (state.getData(), (int) state.getSize());

    ed->setSize (juce::roundToInt (MainPanel::kBaseW * scale), juce::roundToInt (MainPanel::kBaseH * scale));
    auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 2.0f);
    juce::File f = juce::File::getCurrentWorkingDirectory().getChildFile (outPath);
    f.deleteFile();
    juce::FileOutputStream os (f);
    juce::PNGImageFormat().writeImageToStream (img, os);
    std::printf ("saved %s (%d x %d)\n", f.getFullPathName().toRawUTF8(), img.getWidth(), img.getHeight());
    ed.reset();
    settings->setLight (userLight);
    return fails;
}
