#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "FlipEngine.h"

/**
    FlipFX - performance multi-effect (reverse, tape stop, stutter, halftime, scratch, spinback, gate,
    filter sweep, crush, echo throw) with pads, MIDI notes and a step sequencer. Written from scratch;
    not derived from any third-party product.
*/
class FlipProcessor : public juce::AudioProcessor
{
public:
    FlipProcessor();
    ~FlipProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override  { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 4.0; }

    int getNumPrograms() override;
    int getCurrentProgram() override { return currentProgram; }
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    juce::AudioProcessorValueTreeState apvts;
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    static juce::String trigId (int fx) { return "trig" + juce::String (fx); }

    // sequencer patterns (one bit per step) and UI feedback
    std::array<std::atomic<uint32_t>, flip::kNumFx> patterns {};
    std::array<std::atomic<bool>, flip::kNumFx> activeFx {};
    std::atomic<int> step { -1 };

private:
    flip::Params buildParams() const;
    float get (const char* id) const { return apvts.getRawParameterValue (id)->load(); }
    float get (const juce::String& id) const { return apvts.getRawParameterValue (id)->load(); }

    flip::Engine engine;
    std::array<bool, flip::kNumFx> midiHeld {};
    int currentProgram = 0;
    double sr = 48000.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FlipProcessor)
};
