#include "FlipProcessor.h"
#include "FlipEditor.h"

namespace
{
using PV = std::pair<const char*, float>;
struct Preset { const char* name; std::vector<PV> values; std::array<uint32_t, flip::kNumFx> pat; };
const std::vector<Preset>& presets()
{
    using namespace flip;
    static const std::vector<Preset> list =
    {
        { "Init (pads)",                 {}, {} },
        { "Seq: Stutter Fills",          { { "seqOn", 1 }, { "stutLen", 3 } },                          { 0, 0, 0xF000u, 0, 0, 0, 0, 0, 0, 0 } },
        { "Seq: Reverse Every Bar End",  { { "seqOn", 1 }, { "revLen", 0 } },                           { 0xC000u, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
        { "Seq: Trance Gate",            { { "seqOn", 1 }, { "gateRate", 2 }, { "gateDuty", 0.55f } },  { 0, 0, 0, 0, 0, 0, 0xFFFFu, 0, 0, 0 } },
        { "Seq: Halftime Drop",          { { "seqOn", 1 }, { "halfLen", 6 } },                          { 0, 0, 0, 0xFF00u, 0, 0, 0, 0, 0, 0 } },
        { "Seq: Glitch Mix",             { { "seqOn", 1 }, { "stutLen", 2 }, { "stutPitch", 2 }, { "crushBits", 5 } },
                                                                                                         { 0x0080u, 0, 0x3000u, 0, 0x0008u, 0, 0, 0, 0x0C00u, 0 } },
        { "Seq: Scratch Hits",           { { "seqOn", 1 }, { "scrRate", 3 }, { "scrDepth", 0.7f } },    { 0, 0, 0, 0, 0x2222u, 0, 0, 0, 0, 0 } },
        { "Seq: Echo Throws",            { { "seqOn", 1 }, { "echoTime", 2 }, { "echoFb", 0.65f } },    { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x8080u } },
        { "Long Tape Stop (1 bar)",      { { "stopLen", 6 }, { "startLen", 5 }, { "stopCurve", 0.3f } }, {} },
        { "Quick Tape Stop (1/4)",       { { "stopLen", 4 }, { "startLen", 0 } },                       {} },
        { "Stutter Build (rising)",      { { "stutLen", 4 }, { "stutShrink", 0.35f }, { "stutPitch", 1.0f }, { "quantize", 2 } }, {} },
        { "Stutter Fade",                { { "stutLen", 3 }, { "stutDecay", 0.4f }, { "stutGate", 0.6f } }, {} },
        { "DJ Spinback",                 { { "spinLen", 6 }, { "spinSpeed", 4 } },                      {} },
        { "Filter Drop (LP sweep)",      { { "filtType", 0 }, { "filtFrom", 18000 }, { "filtTo", 250 }, { "filtLen", 6 }, { "filtRes", 0.5f } }, {} },
        { "Filter Riser (HP sweep)",     { { "filtType", 1 }, { "filtFrom", 30 }, { "filtTo", 4000 }, { "filtLen", 7 }, { "filtRes", 0.4f } }, {} },
        { "Bitcrush Hit",                { { "crushBits", 4 }, { "crushRate", 0.12f } },               {} },
        { "Dub Echo Throw",              { { "echoTime", 4 }, { "echoFb", 0.75f }, { "echoTone", 2500 }, { "echoMix", 0.7f } }, {} },
        { "Quantised Performance (1/16)",{ { "quantize", 2 } },                                         {} },
    };
    return list;
}
juce::StringArray names (const char* const* a, int n) { juce::StringArray s; for (int i = 0; i < n; ++i) s.add (a[i]); return s; }
}

FlipProcessor::FlipProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "FLIPFX", createParameterLayout())
{
    for (auto& p : patterns) p.store (0);
}

juce::AudioProcessorValueTreeState::ParameterLayout FlipProcessor::createParameterLayout()
{
    using namespace flip;
    using Range = juce::NormalisableRange<float>;
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> p;
    auto F = [&p] (const char* id, const char* name, float lo, float hi, float step, float skew, float def, const char* unit)
    { p.push_back (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { id, 1 }, name, Range (lo, hi, step, skew), def,
                                                                juce::AudioParameterFloatAttributes().withLabel (unit))); };
    auto C = [&p] (const char* id, const char* name, const juce::StringArray& items, int def)
    { p.push_back (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { id, 1 }, name, items, def)); };
    auto B = [&p] (const juce::String& id, const juce::String& name, bool def)
    { p.push_back (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { id, 1 }, name, def)); };

    const auto lens = names (kLenNames, kNumLens);
    juce::StringArray revLens { "Continuous" }; revLens.addArray (lens);
    juce::StringArray startLens { "Instant" }; startLens.addArray (lens);

    for (int f = 0; f < kNumFx; ++f) B (trigId (f), juce::String ("Trigger ") + kFxNames[f], false);
    // global
    B ("seqOn", "Sequencer", false);
    C ("stepLen", "Step Length", names (kStepNames, 3), 1);
    C ("seqSteps", "Steps", { "8", "16", "32" }, 1);
    C ("quantize", "Trigger Quantize", names (kQuantNames, 6), 0);
    F ("mix", "Dry/Wet", 0.0f, 100.0f, 0.1f, 1.0f, 100.0f, "%");
    F ("outGain", "Output Gain", -24.0f, 12.0f, 0.1f, 1.0f, 0.0f, "dB");
    B ("bypass", "Master Off", false);
    // time effects
    C ("revLen", "Reverse Length", revLens, 0);
    C ("stopLen", "Tape Stop Time", lens, 4);
    C ("startLen", "Tape Start Time", startLens, 3);
    F ("stopCurve", "Tape Curve", -1.0f, 1.0f, 0.01f, 1.0f, 0.0f, "");
    C ("stutLen", "Stutter Slice", lens, 3);
    F ("stutDecay", "Stutter Decay", 0.0f, 1.0f, 0.001f, 1.0f, 0.0f, "");
    F ("stutPitch", "Stutter Pitch / Repeat", -12.0f, 12.0f, 0.01f, 1.0f, 0.0f, "st");
    F ("stutShrink", "Stutter Shrink", 0.0f, 1.0f, 0.001f, 1.0f, 0.0f, "");
    F ("stutGate", "Stutter Gate", 0.05f, 1.0f, 0.001f, 1.0f, 1.0f, "");
    F ("halfSpeed", "Halftime Speed", 0.1f, 1.0f, 0.001f, 1.0f, 0.5f, "x");
    C ("halfLen", "Halftime Cycle", lens, 6);
    C ("scrRate", "Scratch Rate", lens, 3);
    F ("scrDepth", "Scratch Depth", 0.0f, 1.0f, 0.001f, 1.0f, 0.5f, "");
    C ("spinLen", "Spinback Time", lens, 4);
    F ("spinSpeed", "Spinback Speed", 1.0f, 8.0f, 0.01f, 1.0f, 3.0f, "x");
    // modulators
    C ("gateRate", "Gate Rate", lens, 2);
    F ("gateDuty", "Gate Duty", 0.02f, 0.98f, 0.001f, 1.0f, 0.5f, "");
    F ("gateSmooth", "Gate Smooth", 0.0f, 1.0f, 0.001f, 1.0f, 0.2f, "");
    C ("filtType", "Filter Type", { "Low-pass", "High-pass", "Band-pass" }, 0);
    F ("filtFrom", "Filter From", 20.0f, 20000.0f, 1.0f, 0.25f, 18000.0f, "Hz");
    F ("filtTo", "Filter To", 20.0f, 20000.0f, 1.0f, 0.25f, 300.0f, "Hz");
    C ("filtLen", "Filter Sweep Time", lens, 5);
    F ("filtRes", "Filter Resonance", 0.0f, 1.0f, 0.001f, 1.0f, 0.3f, "");
    F ("crushBits", "Crush Bits", 1.0f, 16.0f, 0.01f, 1.0f, 6.0f, "bit");
    F ("crushRate", "Crush Rate", 0.005f, 1.0f, 0.001f, 0.4f, 0.25f, "x");
    F ("crushMix", "Crush Mix", 0.0f, 1.0f, 0.001f, 1.0f, 1.0f, "");
    C ("echoTime", "Echo Time", names (kEchoNames, 6), 2);
    F ("echoFb", "Echo Feedback", 0.0f, 0.97f, 0.001f, 1.0f, 0.55f, "");
    F ("echoTone", "Echo Tone", 200.0f, 20000.0f, 1.0f, 0.3f, 4000.0f, "Hz");
    F ("echoMix", "Echo Level", 0.0f, 1.0f, 0.001f, 1.0f, 0.6f, "");
    return { p.begin(), p.end() };
}

bool FlipProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& out = layouts.getMainOutputChannelSet();
    return (out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo())
           && out == layouts.getMainInputChannelSet();
}

flip::Params FlipProcessor::buildParams() const
{
    auto ci = [this] (const char* id) { return (int) std::lround (get (id)); };
    flip::Params q;
    for (int f = 0; f < flip::kNumFx; ++f) q.trig[(size_t) f] = get (trigId (f)) > 0.5f;
    q.seqOn = get ("seqOn") > 0.5f; q.stepLen = ci ("stepLen"); q.seqSteps = ci ("seqSteps") == 0 ? 8 : (ci ("seqSteps") == 2 ? 32 : 16);
    q.quantize = ci ("quantize"); q.mix = get ("mix") * 0.01; q.outGainDb = get ("outGain"); q.bypass = get ("bypass") > 0.5f;
    q.revLen = ci ("revLen"); q.stopLen = ci ("stopLen"); q.startLen = ci ("startLen"); q.stopCurve = get ("stopCurve");
    q.stutLen = ci ("stutLen"); q.stutDecay = get ("stutDecay"); q.stutPitch = get ("stutPitch"); q.stutShrink = get ("stutShrink"); q.stutGate = get ("stutGate");
    q.halfSpeed = get ("halfSpeed"); q.halfLen = ci ("halfLen"); q.scrRate = ci ("scrRate"); q.scrDepth = get ("scrDepth");
    q.spinLen = ci ("spinLen"); q.spinSpeed = get ("spinSpeed");
    q.gateRate = ci ("gateRate"); q.gateDuty = get ("gateDuty"); q.gateSmooth = get ("gateSmooth");
    q.filtType = ci ("filtType"); q.filtFrom = get ("filtFrom"); q.filtTo = get ("filtTo"); q.filtLen = ci ("filtLen"); q.filtRes = get ("filtRes");
    q.crushBits = get ("crushBits"); q.crushRate = get ("crushRate"); q.crushMix = get ("crushMix");
    q.echoTime = ci ("echoTime"); q.echoFb = get ("echoFb"); q.echoTone = get ("echoTone"); q.echoMix = get ("echoMix");
    return q;
}

void FlipProcessor::prepareToPlay (double sampleRate, int)
{
    sr = sampleRate;
    engine.prepare (sampleRate);
    engine.setParams (buildParams());
    midiHeld.fill (false);
    setLatencySamples (0);
}

void FlipProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const int numCh = juce::jmin (buffer.getNumChannels(), 2);
    const int n = buffer.getNumSamples();
    if (numCh == 0 || n == 0) return;

    engine.setParams (buildParams());
    for (int f = 0; f < flip::kNumFx; ++f) engine.setPattern (f, patterns[(size_t) f].load());

    bool playing = false; double ppq = 0, bpm = 120;
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
        {
            playing = pos->getIsPlaying();
            if (auto b = pos->getBpm()) bpm = *b;
            if (auto q = pos->getPpqPosition()) ppq = *q;
        }
    engine.setTransport (playing, ppq, bpm);

    // MIDI notes C1 (36) .. A1 (45) hold the ten effects
    auto midiIt = midi.cbegin();
    float* l = buffer.getWritePointer (0);
    float* r = numCh > 1 ? buffer.getWritePointer (1) : nullptr;
    for (int i = 0; i < n; ++i)
    {
        while (midiIt != midi.cend() && (*midiIt).samplePosition <= i)
        {
            const auto m = (*midiIt).getMessage();
            const int fx = m.getNoteNumber() - 36;
            if (fx >= 0 && fx < flip::kNumFx)
            {
                if (m.isNoteOn()) engine.setMidiHeld (fx, true);
                else if (m.isNoteOff()) engine.setMidiHeld (fx, false);
            }
            if (m.isAllNotesOff() || m.isAllSoundOff()) for (int f = 0; f < flip::kNumFx; ++f) engine.setMidiHeld (f, false);
            ++midiIt;
        }
        double a = l[i], b = r ? r[i] : l[i];
        engine.process (a, b);
        l[i] = (float) (r ? a : 0.5 * (a + b));
        if (r) r[i] = (float) b;
    }
    midi.clear();
    step.store (engine.currentStep());
    for (int f = 0; f < flip::kNumFx; ++f) activeFx[(size_t) f].store (engine.fxActive (f));
}

int FlipProcessor::getNumPrograms() { return (int) presets().size(); }
const juce::String FlipProcessor::getProgramName (int i)
{
    return juce::isPositiveAndBelow (i, getNumPrograms()) ? juce::String (presets()[(size_t) i].name) : juce::String();
}
void FlipProcessor::setCurrentProgram (int index)
{
    if (! juce::isPositiveAndBelow (index, getNumPrograms())) return;
    currentProgram = index;
    for (auto* prm : getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (prm))
            rp->setValueNotifyingHost (rp->getDefaultValue());
    const auto& pr = presets()[(size_t) index];
    for (const auto& kv : pr.values)
        if (auto* prm = apvts.getParameter (kv.first))
            prm->setValueNotifyingHost (prm->convertTo0to1 (kv.second));
    for (int f = 0; f < flip::kNumFx; ++f) patterns[(size_t) f].store (pr.pat[(size_t) f]);
}

void FlipProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    for (int f = 0; f < flip::kNumFx; ++f) state.setProperty ("pat" + juce::String (f), (int) patterns[(size_t) f].load(), nullptr);
    if (auto xml = state.createXml()) copyXmlToBinary (*xml, destData);
}
void FlipProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType()))
        {
            auto tree = juce::ValueTree::fromXml (*xml);
            for (int f = 0; f < flip::kNumFx; ++f) patterns[(size_t) f].store ((uint32_t) (int) tree.getProperty ("pat" + juce::String (f), 0));
            apvts.replaceState (tree);
            for (int f = 0; f < flip::kNumFx; ++f)                       // pads are momentary: never restore them held
                if (auto* prm = apvts.getParameter (trigId (f))) prm->setValueNotifyingHost (0.0f);
        }
}

juce::AudioProcessorEditor* FlipProcessor::createEditor() { return new FlipEditor (*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new FlipProcessor(); }
