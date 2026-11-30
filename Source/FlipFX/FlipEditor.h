#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "FlipProcessor.h"
#include "../UserPresets.h"

class FlipEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit FlipEditor (FlipProcessor&);
    ~FlipEditor() override = default;
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    // momentary pad (shift-click latches)
    struct Pad : public juce::Component
    {
        Pad (FlipProcessor& p, int fx) : proc (p), index (fx) {}
        void paint (juce::Graphics& g) override;
        void mouseDown (const juce::MouseEvent& e) override;
        void mouseUp (const juce::MouseEvent& e) override;
        void set (bool on);
        FlipProcessor& proc; int index; bool latched = false, lit = false;
    };
    // step grid
    struct Grid : public juce::Component
    {
        explicit Grid (FlipProcessor& p) : proc (p) {}
        void paint (juce::Graphics& g) override;
        void mouseDown (const juce::MouseEvent& e) override;
        void mouseDrag (const juce::MouseEvent& e) override;
        void toggleAt (juce::Point<int> pt, bool fromDrag);
        int steps() const;
        FlipProcessor& proc; int dragValue = -1, lastCell = -1;
    };
    struct Item
    {
        juce::String id; int kind = 0, page = 0;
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

    FlipProcessor& processorRef;
    std::vector<std::unique_ptr<Pad>> pads;
    Grid grid;
    std::vector<std::unique_ptr<Item>> items;
    juce::TextButton pageButtons[3] { juce::TextButton ("Perform"), juce::TextButton ("Time FX"), juce::TextButton ("Modulators") };
    juce::Label title, info;
    juce::ComboBox factoryBox;
    atelier::PresetBar presetBar;
    int currentPage = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FlipEditor)
};
