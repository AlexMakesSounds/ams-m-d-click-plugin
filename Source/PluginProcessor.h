#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "Dsp.h"

class MDClickProcessor : public juce::AudioProcessor
{
public:
    MDClickProcessor();

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    void reset() override { engine.reset(); }
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "AMS M-D-Click"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override;
    int getCurrentProgram() override { return currentProgram; }
    void setCurrentProgram (int) override;
    const juce::String getProgramName (int) override;
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    juce::AudioProcessorParameter* getBypassParameter() const override { return apvts.getParameter ("bypass"); }

    juce::AudioProcessorValueTreeState apvts;
    mdc::Declicker engine;
    std::atomic<float> uiScale { 0.0f };       // window size of this instance; 0 = not chosen yet, use the saved preference
    std::atomic<float> restoredScale { 0.0f }; // the size found in the last loaded session state
    std::atomic<int> stateVersion { 0 };       // bumps when a session state is loaded
    std::atomic<int> programVersion { 0 };     // bumps when a preset is loaded (the editor updates its menu)

    double getLatencyMs() const { return 1000.0 * getLatencySamples() / juce::jmax (1.0, getSampleRate()); }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    std::atomic<float>* pSens = nullptr; std::atomic<float>* pFreq = nullptr; std::atomic<float>* pWiden = nullptr;
    std::atomic<float>* pRed = nullptr;  std::atomic<float>* pListen = nullptr; std::atomic<float>* pLink = nullptr;
    std::atomic<float>* pBypass = nullptr;
    int currentProgram = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MDClickProcessor)
};
