#include "PluginProcessor.h"
#include "PluginEditor.h"

using namespace juce;

namespace
{
struct Preset { const char* name; float sens, freq, widen, red; };
// Factory presets: sensitivity %, frequency Hz, widening %, reduction %
const Preset kPresets[] = {
    { "Voice-Over Standard", 50.0f, 2500.0f, 30.0f, 100.0f },
    { "Gentle",              30.0f, 3000.0f, 20.0f,  90.0f },
    { "Aggressive",          75.0f, 2200.0f, 45.0f, 100.0f },
    { "Lip Smacks",          60.0f, 1300.0f, 60.0f, 100.0f },
    { "Bright Clicks Only",  45.0f, 5000.0f, 15.0f, 100.0f },
    { "Podcast / Dialogue",  40.0f, 2800.0f, 30.0f,  85.0f },
};
constexpr int kNumPresets = (int) (sizeof (kPresets) / sizeof (kPresets[0]));

String pct (float v, int) { return String (roundToInt (v)) + " %"; }
String hz (float v, int)  { return v >= 1000.0f ? String (v / 1000.0f, 1) + " kHz" : String (roundToInt (v)) + " Hz"; }
}

MDClickProcessor::MDClickProcessor()
    : AudioProcessor (BusesProperties().withInput ("Input", AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "MDClick", createLayout())
{
    pSens   = apvts.getRawParameterValue ("sensitivity");
    pFreq   = apvts.getRawParameterValue ("frequency");
    pWiden  = apvts.getRawParameterValue ("widening");
    pRed    = apvts.getRawParameterValue ("reduction");
    pListen = apvts.getRawParameterValue ("listen");
    pLink   = apvts.getRawParameterValue ("link");
    pBypass = apvts.getRawParameterValue ("bypass");
}

AudioProcessorValueTreeState::ParameterLayout MDClickProcessor::createLayout()
{
    AudioProcessorValueTreeState::ParameterLayout l;
    auto pctAttr = AudioParameterFloatAttributes().withStringFromValueFunction (pct).withLabel ("%");
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "sensitivity", 1 }, "Sensitivity", NormalisableRange<float> (0.0f, 100.0f, 0.1f), 50.0f, pctAttr));
    NormalisableRange<float> fr (800.0f, 8000.0f, 1.0f);
    fr.setSkewForCentre (2500.0f);
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "frequency", 1 }, "Frequency", fr, 2500.0f,
                                                  AudioParameterFloatAttributes().withStringFromValueFunction (hz).withLabel ("Hz")));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "widening", 1 }, "Click Widening", NormalisableRange<float> (0.0f, 100.0f, 0.1f), 30.0f, pctAttr));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "reduction", 1 }, "Reduction", NormalisableRange<float> (0.0f, 100.0f, 0.1f), 100.0f, pctAttr));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "listen", 1 }, "Listen Clicks Only", false));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "link", 1 }, "Stereo Link", true));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "bypass", 1 }, "Bypass", false));
    return l;
}

bool MDClickProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    if (out != AudioChannelSet::mono() && out != AudioChannelSet::stereo()) return false;
    return layouts.getMainInputChannelSet() == out;
}

void MDClickProcessor::prepareToPlay (double sampleRate, int)
{
    engine.prepare (sampleRate, getTotalNumOutputChannels());
    setLatencySamples (engine.getLatency());
}

void MDClickProcessor::processBlock (AudioBuffer<float>& buffer, MidiBuffer&)
{
    ScopedNoDenormals noDenormals;
    const int nIn = getTotalNumInputChannels(), nOut = getTotalNumOutputChannels();
    for (int c = nIn; c < nOut; ++c) buffer.clear (c, 0, buffer.getNumSamples());

    mdc::Params p;
    p.sensitivity = pSens->load() / 100.0f;
    p.frequency   = pFreq->load();
    p.widening    = pWiden->load() / 100.0f;
    p.reduction   = pRed->load() / 100.0f;
    p.listen      = pListen->load() > 0.5f;
    p.link        = pLink->load() > 0.5f;
    p.bypass      = pBypass->load() > 0.5f;
    engine.process (buffer.getArrayOfWritePointers(), jmin (2, buffer.getNumChannels()), buffer.getNumSamples(), p);
}

//==============================================================================
int MDClickProcessor::getNumPrograms() { return kNumPresets; }
const String MDClickProcessor::getProgramName (int i) { return isPositiveAndBelow (i, kNumPresets) ? kPresets[i].name : ""; }

void MDClickProcessor::setCurrentProgram (int i)
{
    if (! isPositiveAndBelow (i, kNumPresets)) return;
    currentProgram = i;
    const auto& pr = kPresets[i];
    auto set = [this] (const char* id, float v)
    {
        if (auto* prm = apvts.getParameter (id)) prm->setValueNotifyingHost (prm->convertTo0to1 (v));
    };
    set ("sensitivity", pr.sens);
    set ("frequency", pr.freq);
    set ("widening", pr.widen);
    set ("reduction", pr.red);
    ++programVersion;
}

void MDClickProcessor::getStateInformation (MemoryBlock& dest)
{
    auto state = apvts.copyState();
    // "windowScale", not v0.1's "uiScale": that one was always stored as 50 % by mistake
    state.removeProperty ("uiScale", nullptr);
    if (uiScale.load() > 0.0f) state.setProperty ("windowScale", uiScale.load(), nullptr);
    else                       state.removeProperty ("windowScale", nullptr);
    state.setProperty ("program", currentProgram, nullptr);
    if (auto xml = state.createXml()) copyXmlToBinary (*xml, dest);
}

void MDClickProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
        if (xml->hasTagName (apvts.state.getType()))
        {
            auto t = ValueTree::fromXml (*xml);
            restoredScale = (float) (double) t.getProperty ("windowScale", 0.0);
            if (restoredScale.load() > 0.0f) uiScale = restoredScale.load();
            currentProgram = (int) t.getProperty ("program", 0);
            apvts.replaceState (t);
            ++programVersion;
            ++stateVersion;
        }
}

AudioProcessorEditor* MDClickProcessor::createEditor() { return new MDClickEditor (*this); }

AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new MDClickProcessor(); }
