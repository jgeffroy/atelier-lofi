#include "Grade2Editor.h"

namespace
{
const juce::Colour kBg (0xff1a1d22), kPanel (0xff262b33), kAccent (0xff5ad1e8), kText (0xffe6eef0);
}

Grade2Editor::Grade2Editor (Grade2Processor& p)
    : AudioProcessorEditor (&p), processorRef (p), presetBar (p.apvts, "SampleGrade2")
{
    title.setText ("SampleGrade 2", juce::dontSendNotification);
    title.setFont (juce::FontOptions (24.0f, juce::Font::bold));
    title.setColour (juce::Label::textColourId, kAccent);
    addAndMakeVisible (title);
    info.setColour (juce::Label::textColourId, kText.withAlpha (0.7f));
    info.setFont (juce::FontOptions (12.0f));
    addAndMakeVisible (info);

    for (int i = 0; i < processorRef.getNumPrograms(); ++i) factoryBox.addItem (processorRef.getProgramName (i), i + 1);
    factoryBox.setTextWhenNothingSelected ("Factory presets");
    factoryBox.onChange = [this] { processorRef.setCurrentProgram (factoryBox.getSelectedId() - 1); };
    addAndMakeVisible (factoryBox);
    addAndMakeVisible (presetBar);
    for (int i = 0; i < 3; ++i) { pageButtons[i].onClick = [this, i] { showPage (i); }; addAndMakeVisible (pageButtons[i]); }

    // page 0: input stage, anti-alias, sampling
    add ("mode",        "Grade", 2, 0);
    add ("inGain",      "Input Gain (0 dB = 12h)", 0, 0);
    add ("clipLevel",   "Clip Level", 0, 0);
    add ("clipAsym",    "Clip Asymmetry", 0, 0);
    add ("clipSoft",    "Clip Softness", 0, 0);
    add ("aaSlope",     "Anti-Alias Filter", 2, 0);
    add ("aaFreq",      "Anti-Alias Freq", 0, 0);
    add ("aliasing",    "Extra Aliasing", 0, 0);
    add ("rate",        "Sample Rate", 0, 0);
    add ("bits",        "Bit Depth", 0, 0);
    add ("mix",         "Dry/Wet", 0, 0);
    add ("outGain",     "Output Gain", 0, 0);
    add ("bypass",      "Master Off", 1, 0);

    // page 1: codec and playback
    add ("codecOn",     "Codec", 1, 1);
    add ("codecRes",    "Codec Resolution", 0, 1);
    add ("codecAdapt",  "Codec Adapt Speed", 0, 1);
    add ("interp",      "Playback Interpolation", 2, 1);
    add ("images",      "Images (0 = filtered)", 0, 1);
    add ("outTone",     "Output Tone", 0, 1);
    add ("lowCut",      "Low Cut", 0, 1);

    // page 2: noise and output
    add ("noiseOn",     "Noise", 1, 2);
    add ("noiseOffset", "Noise Level", 0, 2);
    add ("hum",         "Hum", 0, 2);
    add ("humFreq",     "Hum Frequency", 2, 2);
    add ("authentic",   "Authentic Level", 1, 2);

    showPage (0);
    setSize (980, 470);
    startTimerHz (20);
}

void Grade2Editor::add (const char* id, const char* text, int kind, int page)
{
    auto it = std::make_unique<Item>();
    it->id = id; it->kind = kind; it->page = page;
    auto& apvts = processorRef.apvts;
    if (kind == 0)
    {
        it->slider = std::make_unique<juce::Slider> (juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow);
        it->slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 80, 16);
        it->slider->setColour (juce::Slider::rotarySliderFillColourId, kAccent);
        it->slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        it->sAtt = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (apvts, id, *it->slider);
    }
    else if (kind == 1)
    {
        it->toggle = std::make_unique<juce::ToggleButton> (text);
        it->toggle->setColour (juce::ToggleButton::tickColourId, kAccent);
        it->bAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (apvts, id, *it->toggle);
    }
    else
    {
        it->combo = std::make_unique<juce::ComboBox>();
        if (auto* ch = dynamic_cast<juce::AudioParameterChoice*> (apvts.getParameter (id))) it->combo->addItemList (ch->choices, 1);
        it->cAtt = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (apvts, id, *it->combo);
    }
    addAndMakeVisible (*it->comp());
    if (kind != 1)
    {
        it->label.setText (text, juce::dontSendNotification);
        it->label.setJustificationType (juce::Justification::centred);
        it->label.setColour (juce::Label::textColourId, kText);
        addAndMakeVisible (it->label);
    }
    items.push_back (std::move (it));
}

void Grade2Editor::showPage (int page)
{
    currentPage = page;
    for (auto& it : items) { const bool v = it->page == page; it->comp()->setVisible (v); it->label.setVisible (v && it->kind != 1); }
    for (int i = 0; i < 3; ++i)
    {
        pageButtons[i].setColour (juce::TextButton::buttonColourId, i == page ? kAccent.darker (0.3f) : juce::Colour (0xff3a3442));
        pageButtons[i].setColour (juce::TextButton::textColourOffId, i == page ? juce::Colours::black : kText);
    }
    resized();
}

void Grade2Editor::timerCallback()
{
    auto& P = processorRef;
    const double lv = P.codecLevels.load();
    info.setText ("Grade rate " + juce::String (P.gradeRate.load(), 1) + " Hz"
                  + "   |  DAC rate " + juce::String (P.dacRate.load(), 1) + " Hz"
                  + "   |  Codec " + (lv > 0 ? juce::String (lv, 1) + " levels" : juce::String ("off"))
                  + "   |  Oversampling x" + juce::String (P.osFactor.load())
                  + "   |  Latency " + juce::String (P.latencyMs.load(), 2) + " ms",
                  juce::dontSendNotification);
}

void Grade2Editor::paint (juce::Graphics& g)
{
    g.fillAll (kBg);
    g.setColour (kPanel);
    g.fillRoundedRectangle (getLocalBounds().reduced (8).withTrimmedTop (76).toFloat(), 8.0f);
}

void Grade2Editor::resized()
{
    auto r = getLocalBounds().reduced (12);
    auto top = r.removeFromTop (34);
    title.setBounds (top.removeFromLeft (130));
    presetBar.setBounds (top.removeFromRight (240).reduced (0, 4));
    top.removeFromRight (8);
    factoryBox.setBounds (top.removeFromRight (230).reduced (0, 4));
    for (auto& b : pageButtons) b.setBounds (top.removeFromLeft (130).reduced (2, 4));
    info.setBounds (r.removeFromTop (22));
    r.removeFromTop (16);
    r = r.reduced (6);
    const int cols = 9, cellW = r.getWidth() / cols, cellH = 118;
    int n = 0;
    for (auto& it : items)
    {
        if (it->page != currentPage) continue;
        auto cell = juce::Rectangle<int> (r.getX() + (n % cols) * cellW, r.getY() + (n / cols) * cellH, cellW, cellH).reduced (4);
        ++n;
        if (it->kind == 0) { it->label.setBounds (cell.removeFromTop (16)); it->slider->setBounds (cell); }
        else if (it->kind == 2) { it->label.setBounds (cell.removeFromTop (16)); it->combo->setBounds (cell.removeFromTop (28)); }
        else it->toggle->setBounds (cell.removeFromTop (28).translated (0, 22));
    }
}
