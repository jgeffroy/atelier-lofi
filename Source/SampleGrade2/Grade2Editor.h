#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "Grade2Processor.h"
#include "../UserPresets.h"

class Grade2Editor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit Grade2Editor (Grade2Processor&);
    ~Grade2Editor() override = default;
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    struct Item
    {
        juce::String id; int kind = 0, page = 0; // kind: 0 knob, 1 toggle, 2 combo
        std::unique_ptr<juce::Slider> slider; std::unique_ptr<juce::ToggleButton> toggle; std::unique_ptr<juce::ComboBox> combo;
        juce::Label label;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> sAtt;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> bAtt;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> cAtt;
        juce::Component* comp() const { return slider ? (juce::Component*) slider.get() : toggle ? (juce::Component*) toggle.get() : (juce::Component*) combo.get(); }
    };
    void add (const char* id, const char* text, int kind, int page);
    void showPage (int page);
    void timerCallback() override;

    Grade2Processor& processorRef;
    std::vector<std::unique_ptr<Item>> items;
    juce::TextButton pageButtons[3] { juce::TextButton ("Input / Sampling"), juce::TextButton ("Codec / Playback"), juce::TextButton ("Noise / Output") };
    juce::Label title, info;
    juce::ComboBox factoryBox;
    atelier::PresetBar presetBar;
    int currentPage = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Grade2Editor)
};
