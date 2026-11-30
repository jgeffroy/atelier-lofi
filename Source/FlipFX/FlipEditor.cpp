#include "FlipEditor.h"

namespace
{
const juce::Colour kBg (0xff17181c), kPanel (0xff23252b), kAccent (0xffb46cff), kText (0xffe9e6f0);
juce::Colour fxColour (int f) { return juce::Colour::fromHSV ((float) f / flip::kNumFx * 0.85f, 0.55f, 0.95f, 1.0f); }
}

// ---------------- pads
void FlipEditor::Pad::set (bool on)
{
    if (auto* prm = proc.apvts.getParameter (FlipProcessor::trigId (index)))
    {
        prm->beginChangeGesture(); prm->setValueNotifyingHost (on ? 1.0f : 0.0f); prm->endChangeGesture();
    }
}
void FlipEditor::Pad::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isShiftDown()) { latched = ! latched; set (latched); }
    else { latched = false; set (true); }
    repaint();
}
void FlipEditor::Pad::mouseUp (const juce::MouseEvent& e)
{
    if (! latched && ! e.mods.isShiftDown()) set (false);
    repaint();
}
void FlipEditor::Pad::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (3.0f);
    const auto col = fxColour (index);
    g.setColour (lit ? col : col.withAlpha (0.18f));
    g.fillRoundedRectangle (r, 8.0f);
    g.setColour (col);
    g.drawRoundedRectangle (r, 8.0f, latched ? 3.0f : 1.2f);
    g.setColour (lit ? juce::Colours::black : kText);
    g.setFont (juce::FontOptions (14.0f, juce::Font::bold));
    g.drawFittedText (flip::kFxNames[index], r.toNearestInt().reduced (4), juce::Justification::centred, 2);
    g.setFont (juce::FontOptions (10.0f));
    static const char* notes[] = { "C1", "C#1", "D1", "D#1", "E1", "F1", "F#1", "G1", "G#1", "A1" };
    g.drawText (notes[index], r.toNearestInt().removeFromBottom (14), juce::Justification::centred);
}

// ---------------- grid
int FlipEditor::Grid::steps() const
{
    const int s = (int) std::lround (proc.apvts.getRawParameterValue ("seqSteps")->load());
    return s == 0 ? 8 : (s == 2 ? 32 : 16);
}
void FlipEditor::Grid::paint (juce::Graphics& g)
{
    const int n = steps();
    auto r = getLocalBounds().toFloat();
    const float labelW = 80.0f, cw = (r.getWidth() - labelW) / n, ch = r.getHeight() / flip::kNumFx;
    const int cur = proc.step.load();
    for (int f = 0; f < flip::kNumFx; ++f)
    {
        g.setColour (kText.withAlpha (0.8f));
        g.setFont (juce::FontOptions (12.0f));
        g.drawText (flip::kFxNames[f], juce::Rectangle<float> (0, f * ch, labelW - 6, ch), juce::Justification::centredRight);
        const uint32_t bits = proc.patterns[(size_t) f].load();
        for (int s = 0; s < n; ++s)
        {
            auto cell = juce::Rectangle<float> (labelW + s * cw, f * ch, cw, ch).reduced (1.5f);
            const bool on = (bits >> s) & 1u;
            g.setColour (on ? fxColour (f) : (s % 4 == 0 ? kPanel.brighter (0.25f) : kPanel.brighter (0.1f)));
            g.fillRoundedRectangle (cell, 3.0f);
            if (s == cur) { g.setColour (juce::Colours::white.withAlpha (0.35f)); g.drawRoundedRectangle (cell, 3.0f, 1.5f); }
        }
    }
}
void FlipEditor::Grid::toggleAt (juce::Point<int> pt, bool fromDrag)
{
    const int n = steps();
    const float labelW = 80.0f, cw = (getWidth() - labelW) / n, ch = (float) getHeight() / flip::kNumFx;
    if (pt.x < labelW) return;
    const int s = (int) ((pt.x - labelW) / cw), f = (int) (pt.y / ch);
    if (s < 0 || s >= n || f < 0 || f >= flip::kNumFx) return;
    const int cell = f * 64 + s;
    if (fromDrag && cell == lastCell) return;
    lastCell = cell;
    auto& pat = proc.patterns[(size_t) f];
    const uint32_t bits = pat.load(), mask = 1u << s;
    if (dragValue < 0) dragValue = (bits & mask) ? 0 : 1;
    pat.store (dragValue ? (bits | mask) : (bits & ~mask));
    repaint();
}
void FlipEditor::Grid::mouseDown (const juce::MouseEvent& e) { dragValue = -1; lastCell = -1; toggleAt (e.getPosition(), false); }
void FlipEditor::Grid::mouseDrag (const juce::MouseEvent& e) { toggleAt (e.getPosition(), true); }

// ---------------- editor
FlipEditor::FlipEditor (FlipProcessor& p)
    : AudioProcessorEditor (&p), processorRef (p), grid (p), presetBar (p.apvts, "FlipFX")
{
    title.setText ("FlipFX", juce::dontSendNotification);
    title.setFont (juce::FontOptions (24.0f, juce::Font::bold));
    title.setColour (juce::Label::textColourId, kAccent);
    addAndMakeVisible (title);
    info.setColour (juce::Label::textColourId, kText.withAlpha (0.7f));
    info.setFont (juce::FontOptions (12.0f));
    info.setText ("Pads: hold to play, Shift+click to latch.  MIDI: C1 to A1 hold the effects.  Grid: click / drag to paint steps.",
                  juce::dontSendNotification);
    addAndMakeVisible (info);
    for (int i = 0; i < processorRef.getNumPrograms(); ++i) factoryBox.addItem (processorRef.getProgramName (i), i + 1);
    factoryBox.setTextWhenNothingSelected ("Factory presets");
    factoryBox.onChange = [this] { processorRef.setCurrentProgram (factoryBox.getSelectedId() - 1); grid.repaint(); };
    addAndMakeVisible (factoryBox);
    addAndMakeVisible (presetBar);
    for (int i = 0; i < 3; ++i) { pageButtons[i].onClick = [this, i] { showPage (i); }; addAndMakeVisible (pageButtons[i]); }
    for (int f = 0; f < flip::kNumFx; ++f) { pads.push_back (std::make_unique<Pad> (p, f)); addAndMakeVisible (*pads.back()); }
    addAndMakeVisible (grid);

    // perform page controls
    add ("seqOn",    "Sequencer", 1, 0);
    add ("stepLen",  "Step Length", 2, 0);
    add ("seqSteps", "Steps", 2, 0);
    add ("quantize", "Trigger Quantize", 2, 0);
    add ("mix",      "Dry/Wet", 0, 0);
    add ("outGain",  "Output Gain", 0, 0);
    add ("bypass",   "Master Off", 1, 0);
    // time effects
    add ("revLen",   "Reverse Length", 2, 1);
    add ("stopLen",  "Tape Stop Time", 2, 1);
    add ("startLen", "Tape Start Time", 2, 1);
    add ("stopCurve","Tape Curve", 0, 1);
    add ("stutLen",  "Stutter Slice", 2, 1);
    add ("stutDecay","Stutter Decay", 0, 1);
    add ("stutPitch","Stutter Pitch / Repeat", 0, 1);
    add ("stutShrink","Stutter Shrink", 0, 1);
    add ("stutGate", "Stutter Gate", 0, 1);
    add ("halfSpeed","Halftime Speed", 0, 1);
    add ("halfLen",  "Halftime Cycle", 2, 1);
    add ("scrRate",  "Scratch Rate", 2, 1);
    add ("scrDepth", "Scratch Depth", 0, 1);
    add ("spinLen",  "Spinback Time", 2, 1);
    add ("spinSpeed","Spinback Speed", 0, 1);
    // modulators
    add ("gateRate", "Gate Rate", 2, 2);
    add ("gateDuty", "Gate Duty", 0, 2);
    add ("gateSmooth","Gate Smooth", 0, 2);
    add ("filtType", "Filter Type", 2, 2);
    add ("filtFrom", "Filter From", 0, 2);
    add ("filtTo",   "Filter To", 0, 2);
    add ("filtLen",  "Filter Sweep Time", 2, 2);
    add ("filtRes",  "Filter Resonance", 0, 2);
    add ("crushBits","Crush Bits", 0, 2);
    add ("crushRate","Crush Rate", 0, 2);
    add ("crushMix", "Crush Mix", 0, 2);
    add ("echoTime", "Echo Time", 2, 2);
    add ("echoFb",   "Echo Feedback", 0, 2);
    add ("echoTone", "Echo Tone", 0, 2);
    add ("echoMix",  "Echo Level", 0, 2);

    showPage (0);
    setSize (1040, 640);
    startTimerHz (30);
}

void FlipEditor::add (const char* id, const char* text, int kind, int page)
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

void FlipEditor::showPage (int page)
{
    currentPage = page;
    for (auto& it : items) { const bool v = it->page == page; it->comp()->setVisible (v); it->label.setVisible (v && it->kind != 1); }
    grid.setVisible (page == 0);
    for (int i = 0; i < 3; ++i)
    {
        pageButtons[i].setColour (juce::TextButton::buttonColourId, i == page ? kAccent.darker (0.3f) : juce::Colour (0xff34323c));
        pageButtons[i].setColour (juce::TextButton::textColourOffId, i == page ? juce::Colours::black : kText);
    }
    resized();
}

void FlipEditor::timerCallback()
{
    for (auto& pd : pads)
    {
        const bool on = processorRef.activeFx[(size_t) pd->index].load();
        if (on != pd->lit) { pd->lit = on; pd->repaint(); }
    }
    if (currentPage == 0) grid.repaint();
}

void FlipEditor::paint (juce::Graphics& g)
{
    g.fillAll (kBg);
    g.setColour (kPanel);
    g.fillRoundedRectangle (getLocalBounds().reduced (8).withTrimmedTop (170).toFloat(), 8.0f);
}

void FlipEditor::resized()
{
    auto r = getLocalBounds().reduced (12);
    auto top = r.removeFromTop (34);
    title.setBounds (top.removeFromLeft (110));
    presetBar.setBounds (top.removeFromRight (240).reduced (0, 4));
    top.removeFromRight (8);
    factoryBox.setBounds (top.removeFromRight (240).reduced (0, 4));
    for (auto& b : pageButtons) b.setBounds (top.removeFromLeft (120).reduced (2, 4));
    auto padRow = r.removeFromTop (96).reduced (0, 6);
    const int pw = padRow.getWidth() / flip::kNumFx;
    for (auto& pd : pads) pd->setBounds (padRow.removeFromLeft (pw));
    info.setBounds (r.removeFromTop (22));
    r.removeFromTop (14);
    r = r.reduced (8);
    if (currentPage == 0)
    {
        auto side = r.removeFromRight (200);
        grid.setBounds (r.reduced (4));
        int y = side.getY();
        for (auto& it : items)
        {
            if (it->page != 0) continue;
            if (it->kind == 0) { it->label.setBounds (side.getX(), y, side.getWidth(), 16); it->slider->setBounds (side.getX() + 40, y + 16, 120, 70); y += 90; }
            else if (it->kind == 2) { it->label.setBounds (side.getX(), y, side.getWidth(), 16); it->combo->setBounds (side.getX() + 10, y + 16, side.getWidth() - 20, 24); y += 44; }
            else { it->toggle->setBounds (side.getX() + 10, y, side.getWidth() - 20, 24); y += 28; }
        }
        return;
    }
    const int cols = 8, cellW = r.getWidth() / cols, cellH = 112;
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
