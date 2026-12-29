// Loads the real plugin offline, plays a synthetic voice-over take with mouth clicks through it,
// and saves a picture of its window:   ./mdc_snapshot out.png [scale]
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
    return 0;
}
