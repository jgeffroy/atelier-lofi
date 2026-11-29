#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "Grade2Engine.h"

/**
    SampleGrade 2 - phrase sampler grades measured on real units (anti-alias, ADPCM codec, raw
    zero-order hold playback, input clipping). Written from scratch; not derived from any third-party product.
*/
class Grade2Processor : public juce::AudioProcessor
{
public:
    Grade2Processor();
    ~Grade2Processor() override = default;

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

    // read by the editor
    std::atomic<double> gradeRate { 15625.0 }, dacRate { 15625.0 }, codecLevels { 8.0 }, latencyMs { 0.0 };
    std::atomic<int> osFactor { 4 };

private:
    grade2::Params buildParams() const;
    float get (const char* id) const { return apvts.getRawParameterValue (id)->load(); }

    grade2::Engine engine;
    int currentProgram = 0;
    double sr = 48000.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Grade2Processor)
};
