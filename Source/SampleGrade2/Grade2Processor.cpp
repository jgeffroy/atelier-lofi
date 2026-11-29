#include "Grade2Processor.h"
#include "Grade2Editor.h"

namespace
{
using PV = std::pair<const char*, float>;
struct Preset { const char* name; std::vector<PV> values; };
const std::vector<Preset>& presets()
{
    static const std::vector<Preset> list =
    {
        { "Init (A Standard, gain 12h)",      {} },
        { "A Hi-Fi",                          { { "mode", 0 } } },
        { "A Standard driven (13h)",          { { "inGain", 5.3f } } },
        { "A Lo-Fi 1",                        { { "mode", 2 } } },
        { "A Lo-Fi 1 driven (13h)",           { { "mode", 2 }, { "inGain", 8.4f } } },
        { "A Lo-Fi 2",                        { { "mode", 3 } } },
        { "A Lo-Fi 2 crunch",                 { { "mode", 3 }, { "inGain", 9 }, { "codecRes", 0.6f }, { "codecAdapt", 1.6f }, { "outGain", -3 } } },
        { "B Standard",                       { { "mode", 4 } } },
        { "B Long",                           { { "mode", 5 } } },
        { "B Lo-Fi",                          { { "mode", 6 } } },
        { "Images x2 (metallic)",             { { "images", 200 } } },
        { "Smooth (images filtered)",         { { "mode", 2 }, { "images", 0 }, { "interp", 3 } } },
        { "Alias heaven",                     { { "mode", 2 }, { "aaSlope", 1 }, { "rate", 0.6f } } },
        { "Codec crunch",                     { { "codecRes", 0.4f }, { "codecAdapt", 2.5f } } },
        { "8-bit PCM (no codec)",             { { "codecOn", 0 }, { "bits", 8 }, { "mode", 2 } } },
        { "Dusty old unit",                   { { "mode", 2 }, { "noiseOffset", 14 }, { "hum", 25 }, { "outTone", 0.55f }, { "inGain", 4 } } },
        { "Lo-Fi extreme",                    { { "mode", 3 }, { "rate", 0.5f }, { "inGain", 14 }, { "codecRes", 0.5f }, { "aaSlope", 2 }, { "images", 160 }, { "outGain", -5 } } },
        { "Telephone sampler",                { { "mode", 3 }, { "lowCut", 300 }, { "outTone", 0.25f }, { "inGain", 6 } } },
    };
    return list;
}
}

Grade2Processor::Grade2Processor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "SAMPLEGRADE2", createParameterLayout())
{
}

juce::AudioProcessorValueTreeState::ParameterLayout Grade2Processor::createParameterLayout()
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

    juce::StringArray modes;
    for (auto& m : grade2::kModes) modes.add (m.name);

    C ("mode",        "Grade", modes, 1);
    // input stage
    F ("inGain",      "Input Gain (0 dB = 12h)", -24.0f, 36.0f, 0.1f, 1.0f, 0.0f, "dB");
    F ("clipLevel",   "Clip Level", -24.0f, 12.0f, 0.1f, 1.0f, 0.0f, "dB");
    F ("clipAsym",    "Clip Asymmetry", 0.0f, 95.0f, 0.1f, 1.0f, 40.0f, "%");
    F ("clipSoft",    "Clip Softness", 0.0f, 100.0f, 0.1f, 1.0f, 0.0f, "%");
    // anti-alias / sampling
    C ("aaSlope",     "Anti-Alias Filter", { "Mode", "Off", "Gentle", "Medium", "Steep", "Brick" }, 0);
    F ("aaFreq",      "Anti-Alias Freq", 0.25f, 4.0f, 0.001f, 0.5f, 1.0f, "x");
    F ("aliasing",    "Extra Aliasing", 0.0f, 100.0f, 0.1f, 1.0f, 0.0f, "%");
    F ("rate",        "Sample Rate", 0.1f, 2.0f, 0.001f, 0.5f, 1.0f, "x");
    F ("bits",        "Bit Depth", 2.0f, 16.0f, 0.01f, 1.0f, 16.0f, "bit");
    // codec
    B ("codecOn",     "Codec", true);
    F ("codecRes",    "Codec Resolution", 0.25f, 4.0f, 0.001f, 0.5f, 1.0f, "x");
    F ("codecAdapt",  "Codec Adapt Speed", 0.25f, 4.0f, 0.001f, 0.5f, 1.0f, "x");
    // playback
    C ("interp",      "Playback Interpolation", { "Mode", "Hold", "Linear", "Cubic" }, 0);
    F ("images",      "Images (0 = filtered)", 0.0f, 300.0f, 0.1f, 1.0f, 100.0f, "%");
    F ("outTone",     "Output Tone", 0.1f, 2.0f, 0.001f, 0.5f, 1.0f, "x");
    F ("lowCut",      "Low Cut", 5.0f, 400.0f, 0.1f, 0.4f, 10.0f, "Hz");
    // noise
    B ("noiseOn",     "Noise", true);
    F ("noiseOffset", "Noise Level", -40.0f, 40.0f, 0.1f, 1.0f, 0.0f, "dB");
    F ("hum",         "Hum", 0.0f, 100.0f, 0.1f, 1.0f, 0.0f, "%");
    C ("humFreq",     "Hum Frequency", { "50 Hz", "60 Hz" }, 0);
    // output
    B ("authentic",   "Authentic Level", false);
    F ("outGain",     "Output Gain", -24.0f, 24.0f, 0.1f, 1.0f, 0.0f, "dB");
    F ("mix",         "Dry/Wet", 0.0f, 100.0f, 0.1f, 1.0f, 100.0f, "%");
    B ("bypass",      "Master Off", false);
    return { p.begin(), p.end() };
}

bool Grade2Processor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& out = layouts.getMainOutputChannelSet();
    return (out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo())
           && out == layouts.getMainInputChannelSet();
}

grade2::Params Grade2Processor::buildParams() const
{
    auto ci = [this] (const char* id) { return (int) std::lround (get (id)); };
    grade2::Params q;
    q.mode = juce::jlimit (0, grade2::kNumModes - 1, ci ("mode"));
    const auto& md = grade2::kModes[q.mode];
    q.inGainDb = get ("inGain"); q.clipDb = get ("clipLevel"); q.clipAsym = get ("clipAsym") * 0.01; q.clipSoft = get ("clipSoft") * 0.01;
    q.aaSlope = ci ("aaSlope"); q.aaFreq = get ("aaFreq"); q.aliasing = get ("aliasing") * 0.01;
    q.rateMul = get ("rate"); q.bits = get ("bits");
    q.codecLevels = get ("codecOn") > 0.5f ? juce::jlimit (2.0, 64.0, md.levels * get ("codecRes")) : 0.0;
    q.codecAdapt = get ("codecAdapt");
    q.interp = ci ("interp") - 1;
    q.images = get ("images") * 0.01;
    const float tone = get ("outTone");
    q.outLpHz = std::abs (tone - 1.0f) < 0.002f ? -1.0 : juce::jmin (60000.0, md.outLpHz * tone);
    q.lowCutHz = get ("lowCut");
    q.noiseDb = get ("noiseOn") > 0.5f ? md.noiseDb + get ("noiseOffset") : -150.0;
    q.hum = get ("hum") * 0.01; q.hum60 = ci ("humFreq") == 1;
    q.authenticLevel = get ("authentic") > 0.5f; q.outGainDb = get ("outGain"); q.mix = get ("mix") * 0.01;
    q.bypass = get ("bypass") > 0.5f;
    return q;
}

void Grade2Processor::prepareToPlay (double sampleRate, int)
{
    sr = sampleRate;
    engine.setParams (buildParams());
    engine.prepare (sampleRate);
    setLatencySamples (engine.latencySamples());
    latencyMs.store (1000.0 * engine.latencySamples() / sampleRate);
}

void Grade2Processor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const int numCh = juce::jmin (buffer.getNumChannels(), 2);
    const int n = buffer.getNumSamples();
    if (numCh == 0 || n == 0) return;

    engine.setParams (buildParams());
    if (engine.latencySamples() != getLatencySamples()) setLatencySamples (engine.latencySamples());
    gradeRate.store (engine.gradeRate()); dacRate.store (engine.dacRate()); codecLevels.store (engine.codecLevelsUsed());
    osFactor.store (engine.oversampling()); latencyMs.store (1000.0 * engine.latencySamples() / sr);

    float* l = buffer.getWritePointer (0);
    float* r = numCh > 1 ? buffer.getWritePointer (1) : nullptr;
    for (int i = 0; i < n; ++i)
    {
        double a = l[i], b = r ? r[i] : l[i];
        engine.process (a, b);
        l[i] = (float) (r ? a : 0.5 * (a + b));
        if (r) r[i] = (float) b;
    }
}

int Grade2Processor::getNumPrograms() { return (int) presets().size(); }
const juce::String Grade2Processor::getProgramName (int i)
{
    return juce::isPositiveAndBelow (i, getNumPrograms()) ? juce::String (presets()[(size_t) i].name) : juce::String();
}
void Grade2Processor::setCurrentProgram (int index)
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

void Grade2Processor::getStateInformation (juce::MemoryBlock& destData)
{
    if (auto xml = apvts.copyState().createXml()) copyXmlToBinary (*xml, destData);
}
void Grade2Processor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType()))
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

juce::AudioProcessorEditor* Grade2Processor::createEditor() { return new Grade2Editor (*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Grade2Processor(); }
