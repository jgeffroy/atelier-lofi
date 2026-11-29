#include "SnapEditor.h"

namespace
{
const juce::Colour kBg (0xff1b1d1f), kPanel (0xff272a2e), kAccent (0xffff7a45), kText (0xffeceae6);
const juce::Colour kBand[3] { juce::Colour (0xffff7a45), juce::Colour (0xff5ad1e8), juce::Colour (0xffc9e85a) };
}

SnapEditor::SnapEditor (SnapProcessor& p)
    : AudioProcessorEditor (&p), processorRef (p), presetBar (p.apvts, "SnapShape")
{
    title.setText ("SnapShape", juce::dontSendNotification);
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

    // page 0: shape
    add ("attack",      "Attack", 0, 0);
    add ("sustain",     "Sustain", 0, 0);
    add ("range",       "Range", 2, 0);
    add ("attackMs",    "Transient Length", 0, 0);
    add ("sustainMs",   "Sustain Length", 0, 0);
    add ("shape",       "Shape", 2, 0);
    add ("sensitivity", "Sensitivity", 0, 0);
    add ("threshold",   "Threshold (-90 = off)", 0, 0);
    add ("lookahead",   "Look-ahead", 0, 0);
    add ("listen",      "Listen", 2, 0);
    add ("outGain",     "Output Gain", 0, 0);
    add ("mix",         "Dry/Wet", 0, 0);
    add ("clipper",     "Soft Clipper", 1, 0);
    add ("bypass",      "Master Off", 1, 0);

    // page 1: bands
    add ("bands",       "Bands", 2, 1);
    add ("xover1",      "Crossover Low", 0, 1);
    add ("xover2",      "Crossover High", 0, 1);
    add ("bandLink",    "Band Link", 0, 1);
    add ("lowAtk",      "Low Attack", 0, 1);
    add ("midAtk",      "Mid Attack", 0, 1);
    add ("highAtk",     "High Attack", 0, 1);
    add ("lowSus",      "Low Sustain", 0, 1);
    add ("midSus",      "Mid Sustain", 0, 1);
    add ("highSus",     "High Sustain", 0, 1);

    // page 2: detector and colour
    add ("focusHp",     "Detector High-Pass", 0, 2);
    add ("focusLp",     "Detector Low-Pass", 0, 2);
    add ("stereoLink",  "Stereo Link", 0, 2);
    add ("extSc",       "External Sidechain", 1, 2);
    add ("warmth",      "Transient Warmth", 0, 2);
    add ("transTone",   "Transient Tone", 0, 2);
    add ("susTone",     "Sustain Tone", 0, 2);

    showPage (0);
    setSize (980, 600);
    startTimerHz (20);
}

void SnapEditor::add (const char* id, const char* text, int kind, int page)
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

void SnapEditor::showPage (int page)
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

void SnapEditor::timerCallback()
{
    auto& E = processorRef.engine;
    info.setText ("Latency " + juce::String (1000.0 * E.latencySamples() / juce::jmax (1.0, processorRef.getSampleRate()), 2) + " ms"
                  + "   |  Bands " + juce::String (E.activeBands())
                  + "   |  Scope: input (grey), output (white), gain per band (colour, +-24 dB)",
                  juce::dontSendNotification);
    repaint (scope);
}

void SnapEditor::paint (juce::Graphics& g)
{
    g.fillAll (kBg);
    g.setColour (kPanel);
    g.fillRoundedRectangle (getLocalBounds().reduced (8).withTrimmedTop (196).toFloat(), 8.0f);
    if (scope.isEmpty()) return;
    g.setColour (kPanel);
    g.fillRoundedRectangle (scope.toFloat(), 6.0f);
    auto r = scope.toFloat().reduced (8.0f, 6.0f);
    auto& E = processorRef.engine;
    const int w = E.meterWrite.load (std::memory_order_acquire);
    const int n = juce::jmin (snap::Engine::kMeterSize - 8, (int) r.getWidth());
    const float mid = r.getCentreY(), half = r.getHeight() * 0.5f;
    // level traces (dB scale -60..0 mapped to 0..half, mirrored)
    auto lvl = [&] (float v) { const float db = juce::jlimit (-60.0f, 0.0f, juce::Decibels::gainToDecibels (v, -60.0f)); return (db + 60.0f) / 60.0f * half; };
    juce::Path in, out;
    for (int i = 0; i < n; ++i)
    {
        const auto& f = E.meter[(size_t) ((w - n + i) & (snap::Engine::kMeterSize - 1))];
        const float x = r.getX() + (float) i / (float) n * r.getWidth();
        g.setColour (juce::Colours::grey.withAlpha (0.35f));
        g.drawVerticalLine ((int) x, mid - lvl (f.inPk), mid + lvl (f.inPk));
        g.setColour (kText.withAlpha (0.55f));
        g.drawVerticalLine ((int) x, mid - lvl (f.outPk) * 0.98f, mid - lvl (f.outPk) * 0.98f + 1.5f);
    }
    // gain curves per band (+-24 dB over the full height)
    for (int b = 0; b < E.activeBands(); ++b)
    {
        juce::Path p;
        for (int i = 0; i < n; ++i)
        {
            const auto& f = E.meter[(size_t) ((w - n + i) & (snap::Engine::kMeterSize - 1))];
            const float x = r.getX() + (float) i / (float) n * r.getWidth();
            const float y = mid - juce::jlimit (-24.0f, 24.0f, f.gainDb[b]) / 24.0f * half;
            if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
        }
        g.setColour (kBand[b]);
        g.strokePath (p, juce::PathStrokeType (1.6f));
    }
    g.setColour (kText.withAlpha (0.25f));
    g.drawHorizontalLine ((int) mid, r.getX(), r.getRight());
}

void SnapEditor::resized()
{
    auto r = getLocalBounds().reduced (12);
    auto top = r.removeFromTop (34);
    title.setBounds (top.removeFromLeft (130));
    presetBar.setBounds (top.removeFromRight (240).reduced (0, 4));
    top.removeFromRight (8);
    factoryBox.setBounds (top.removeFromRight (230).reduced (0, 4));
    for (auto& b : pageButtons) b.setBounds (top.removeFromLeft (130).reduced (2, 4));
    scope = r.removeFromTop (118).reduced (0, 6);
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
