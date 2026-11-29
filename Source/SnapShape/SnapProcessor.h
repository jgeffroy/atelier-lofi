#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "SnapEngine.h"

/**
    SnapShape - differential-envelope transient shaper (multiband, look-ahead, sidechain,
    listen modes, transient saturation). Written from scratch; not derived from any third-party product.
*/
class SnapProcessor : public juce::AudioProcessor
{
public:
    SnapProcessor();
    ~SnapProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override  { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.05; }

    int getNumPrograms() override;
    int getCurrentProgram() override { return currentProgram; }
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    juce::AudioProcessorValueTreeState apvts;
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    snap::Engine engine;   // public: the editor reads its meter ring

private:
    snap::Params buildParams() const;
    float get (const char* id) const { return apvts.getRawParameterValue (id)->load(); }

    int currentProgram = 0;
    double sr = 48000.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SnapProcessor)
};
