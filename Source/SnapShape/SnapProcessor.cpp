#include "SnapProcessor.h"
#include "SnapEditor.h"

namespace
{
using PV = std::pair<const char*, float>;
struct Preset { const char* name; std::vector<PV> values; };
const std::vector<Preset>& presets()
{
    static const std::vector<Preset> list =
    {
        { "Init",                          {} },
        { "Kick Punch",                    { { "attack", 60 }, { "attackMs", 12 }, { "shape", 0 }, { "focusHp", 40 } } },
        { "Kick Tighten (short tail)",     { { "attack", 25 }, { "sustain", -60 }, { "sustainMs", 180 } } },
        { "Kick Click (highs only)",       { { "bands", 1 }, { "xover1", 250 }, { "attack", 80 }, { "lowAtk", 0 }, { "warmth", 30 } } },
        { "Snare Crack",                   { { "attack", 70 }, { "attackMs", 8 }, { "shape", 0 }, { "transTone", 35 } } },
        { "Snare Fat (sustain)",           { { "attack", 20 }, { "sustain", 55 }, { "sustainMs", 350 }, { "susTone", -25 } } },
        { "Gated Snare",                   { { "attack", 30 }, { "sustain", -100 }, { "range", 1 }, { "sustainMs", 120 } } },
        { "Drum Bus Snap (3 bands)",       { { "bands", 2 }, { "attack", 40 }, { "lowAtk", 60 }, { "highAtk", 120 }, { "bandLink", 30 }, { "mix", 70 } } },
        { "Room Killer",                   { { "sustain", -70 }, { "sustainMs", 300 }, { "lookahead", 3 } } },
        { "Room Boost",                    { { "sustain", 70 }, { "sustainMs", 600 }, { "threshold", -50 } } },
        { "808 / Bass Pluck",              { { "bands", 1 }, { "xover1", 120 }, { "attack", 60 }, { "lowAtk", 30 }, { "midAtk", 140 }, { "lookahead", 4 } } },
        { "Acoustic Guitar Pick",          { { "attack", 45 }, { "attackMs", 6 }, { "shape", 1 }, { "focusHp", 300 } } },
        { "Soften Harsh Attacks",          { { "attack", -60 }, { "attackMs", 5 }, { "shape", 2 }, { "transTone", -30 } } },
        { "Vocal Up Front",                { { "attack", 25 }, { "sustain", -20 }, { "attackMs", 20 }, { "shape", 2 } } },
        { "Piano Clarity",                 { { "attack", 35 }, { "sustain", -15 }, { "attackMs", 15 } } },
        { "Loop Smash (x4)",               { { "attack", 70 }, { "sustain", -40 }, { "range", 2 }, { "warmth", 50 }, { "mix", 60 } } },
        { "Low Sustain Only (tame boom)",  { { "bands", 1 }, { "xover1", 150 }, { "sustain", -80 }, { "midSus", 0 } } },
        { "Saturated Transients",          { { "attack", 40 }, { "warmth", 90 }, { "transTone", 20 } } },
    };
    return list;
}
}

SnapProcessor::SnapProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)
                          .withInput  ("Sidechain", juce::AudioChannelSet::stereo(), false)),
      apvts (*this, nullptr, "SNAPSHAPE", createParameterLayout())
{
}

juce::AudioProcessorValueTreeState::ParameterLayout SnapProcessor::createParameterLayout()
{
    using Range = juce::NormalisableRange<float>;
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> p;
    auto F = [&p] (const char* id, const char* name, float lo, float hi, float step, float skew, float def, const char* unit)
    { p.push_back (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { id, 1 }, name, Range (lo, hi, step, skew), def,
                                                                juce::AudioParameterFloatAttributes().withLabel (unit))); };
    auto C = [&p] (const char* id, const char* name, const juce::StringArray& items, int def)
    { p.push_back (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { id, 1 }, name, items, def)); };
    auto B = [&p] (const char* id, const char* name, bool def)
    { p.push_back (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { id, 1 }, name, def)); };

    F ("attack",     "Attack", -100.0f, 100.0f, 0.1f, 1.0f, 0.0f, "%");
    F ("sustain",    "Sustain", -100.0f, 100.0f, 0.1f, 1.0f, 0.0f, "%");
    C ("range",      "Range", { "12 dB (x1)", "24 dB (x2)", "48 dB (x4)" }, 0);
    F ("attackMs",   "Transient Length", 0.5f, 100.0f, 0.01f, 0.4f, 15.0f, "ms");
    F ("sustainMs",  "Sustain Length", 10.0f, 2000.0f, 0.1f, 0.4f, 250.0f, "ms");
    C ("shape",      "Shape", { "Sharp", "Mid", "Soft" }, 1);
    F ("sensitivity","Sensitivity", 0.25f, 4.0f, 0.001f, 0.5f, 1.0f, "x");
    F ("threshold",  "Threshold (-90 = off)", -90.0f, 0.0f, 0.1f, 1.0f, -90.0f, "dB");
    F ("lookahead",  "Look-ahead", 0.0f, 10.0f, 0.01f, 1.0f, 2.0f, "ms");
    // bands
    C ("bands",      "Bands", { "1", "2", "3" }, 0);
    F ("xover1",     "Crossover Low", 40.0f, 1000.0f, 1.0f, 0.4f, 150.0f, "Hz");
    F ("xover2",     "Crossover High", 1000.0f, 12000.0f, 1.0f, 0.4f, 3000.0f, "Hz");
    F ("lowAtk",     "Low Attack", -200.0f, 200.0f, 0.1f, 1.0f, 100.0f, "%");
    F ("midAtk",     "Mid Attack", -200.0f, 200.0f, 0.1f, 1.0f, 100.0f, "%");
    F ("highAtk",    "High Attack", -200.0f, 200.0f, 0.1f, 1.0f, 100.0f, "%");
    F ("lowSus",     "Low Sustain", -200.0f, 200.0f, 0.1f, 1.0f, 100.0f, "%");
    F ("midSus",     "Mid Sustain", -200.0f, 200.0f, 0.1f, 1.0f, 100.0f, "%");
    F ("highSus",    "High Sustain", -200.0f, 200.0f, 0.1f, 1.0f, 100.0f, "%");
    F ("bandLink",   "Band Link", 0.0f, 100.0f, 0.1f, 1.0f, 0.0f, "%");
    // detector
    F ("focusHp",    "Detector High-Pass", 10.0f, 5000.0f, 1.0f, 0.3f, 20.0f, "Hz");
    F ("focusLp",    "Detector Low-Pass", 200.0f, 22000.0f, 1.0f, 0.3f, 22000.0f, "Hz");
    B ("extSc",      "External Sidechain", false);
    F ("stereoLink", "Stereo Link", 0.0f, 100.0f, 0.1f, 1.0f, 100.0f, "%");
    // colour and output
    F ("warmth",     "Transient Warmth", 0.0f, 100.0f, 0.1f, 1.0f, 0.0f, "%");
    F ("transTone",  "Transient Tone", -100.0f, 100.0f, 0.1f, 1.0f, 0.0f, "%");
    F ("susTone",    "Sustain Tone", -100.0f, 100.0f, 0.1f, 1.0f, 0.0f, "%");
    C ("listen",     "Listen", { "Output", "Transient", "Sustain", "Delta", "Detector" }, 0);
    B ("clipper",    "Soft Clipper", true);
    F ("outGain",    "Output Gain", -24.0f, 24.0f, 0.1f, 1.0f, 0.0f, "dB");
    F ("mix",        "Dry/Wet", 0.0f, 100.0f, 0.1f, 1.0f, 100.0f, "%");
    B ("bypass",     "Master Off", false);
    return { p.begin(), p.end() };
}

bool SnapProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& out = layouts.getMainOutputChannelSet();
    if (! (out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo()) || out != layouts.getMainInputChannelSet())
        return false;
    if (layouts.inputBuses.size() > 1)
    {
        const auto& sc = layouts.inputBuses[1];
        if (! (sc.isDisabled() || sc == juce::AudioChannelSet::mono() || sc == juce::AudioChannelSet::stereo())) return false;
    }
    return true;
}

snap::Params SnapProcessor::buildParams() const
{
    auto ci = [this] (const char* id) { return (int) std::lround (get (id)); };
    snap::Params q;
    q.attack = get ("attack") * 0.01; q.sustain = get ("sustain") * 0.01; q.rangeIdx = ci ("range");
    q.attackMs = get ("attackMs"); q.sustainMs = get ("sustainMs"); q.shape = ci ("shape");
    q.sensitivity = get ("sensitivity"); q.thresholdDb = get ("threshold"); q.lookaheadMs = get ("lookahead");
    q.bands = ci ("bands") + 1; q.xover1 = get ("xover1"); q.xover2 = get ("xover2");
    q.bandAttack = { get ("lowAtk") * 0.01, get ("midAtk") * 0.01, get ("highAtk") * 0.01 };
    q.bandSustain = { get ("lowSus") * 0.01, get ("midSus") * 0.01, get ("highSus") * 0.01 };
    q.bandLink = get ("bandLink") * 0.01;
    q.focusHp = get ("focusHp"); q.focusLp = get ("focusLp"); q.externalSc = get ("extSc") > 0.5f; q.stereoLink = get ("stereoLink") * 0.01;
    q.warmth = get ("warmth") * 0.01; q.transientTone = get ("transTone") * 0.01; q.sustainTone = get ("susTone") * 0.01;
    q.listen = ci ("listen"); q.clipper = get ("clipper") > 0.5f; q.outGainDb = get ("outGain"); q.mix = get ("mix") * 0.01;
    q.bypass = get ("bypass") > 0.5f;
    return q;
}

void SnapProcessor::prepareToPlay (double sampleRate, int)
{
    sr = sampleRate;
    engine.setParams (buildParams());
    engine.prepare (sampleRate);
    setLatencySamples (engine.latencySamples());
}

void SnapProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    auto main = getBusBuffer (buffer, true, 0);
    const int numCh = juce::jmin (main.getNumChannels(), 2);
    const int n = buffer.getNumSamples();
    if (numCh == 0 || n == 0) return;

    engine.setParams (buildParams());
    if (engine.latencySamples() != getLatencySamples()) setLatencySamples (engine.latencySamples());

    const float* scL = nullptr; const float* scR = nullptr;
    if (getBusCount (true) > 1 && getBus (true, 1) != nullptr && getBus (true, 1)->isEnabled())
    {
        auto sc = getBusBuffer (buffer, true, 1);
        if (sc.getNumChannels() > 0) { scL = sc.getReadPointer (0); scR = sc.getNumChannels() > 1 ? sc.getReadPointer (1) : scL; }
    }

    float* l = main.getWritePointer (0);
    float* r = numCh > 1 ? main.getWritePointer (1) : nullptr;
    for (int i = 0; i < n; ++i)
    {
        double a = l[i], b = r ? r[i] : l[i];
        const double sl = scL ? scL[i] : a, srr = scR ? scR[i] : b;
        engine.process (a, b, sl, srr);
        l[i] = (float) (r ? a : 0.5 * (a + b));
        if (r) r[i] = (float) b;
    }
}

int SnapProcessor::getNumPrograms() { return (int) presets().size(); }
const juce::String SnapProcessor::getProgramName (int i)
{
    return juce::isPositiveAndBelow (i, getNumPrograms()) ? juce::String (presets()[(size_t) i].name) : juce::String();
}
void SnapProcessor::setCurrentProgram (int index)
{
    if (! juce::isPositiveAndBelow (index, getNumPrograms())) return;
    currentProgram = index;
    for (auto* prm : getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (prm))
            rp->setValueNotifyingHost (rp->getDefaultValue());
    for (const auto& kv : presets()[(size_t) index].values)
        if (auto* prm = apvts.getParameter (kv.first))
            prm->setValueNotifyingHost (prm->convertTo0to1 (kv.second));
}

void SnapProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (auto xml = apvts.copyState().createXml()) copyXmlToBinary (*xml, destData);
}
void SnapProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType()))
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

juce::AudioProcessorEditor* SnapProcessor::createEditor() { return new SnapEditor (*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new SnapProcessor(); }
