#include "PluginEditor.h"

namespace Colours_
{
    const juce::Colour bg       { 0xff17130f };
    const juce::Colour panel    { 0xff221c16 };
    const juce::Colour panelEdge{ 0xff3a2f24 };
    const juce::Colour text     { 0xffe9dcc6 };
    const juce::Colour dim      { 0xff8c7b66 };
    const juce::Colour accent   { 0xffe8833a }; // warm tape orange
    const juce::Colour hot      { 0xffe2462f }; // > 100 % / clipping
    const juce::Colour track    { 0xff3b3128 };
}

// =============================================================================================
DirtLookAndFeel::DirtLookAndFeel()
{
    using namespace Colours_;
    setColour (juce::Slider::textBoxTextColourId, text);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
    setColour (juce::Label::textColourId, text);
    setColour (juce::ComboBox::backgroundColourId, panel.darker (0.3f));
    setColour (juce::ComboBox::outlineColourId, panelEdge);
    setColour (juce::ComboBox::textColourId, text);
    setColour (juce::ComboBox::arrowColourId, accent);
    setColour (juce::PopupMenu::backgroundColourId, panel);
    setColour (juce::PopupMenu::textColourId, text);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, accent.withAlpha (0.35f));
    setColour (juce::ToggleButton::textColourId, text);
}

void DirtLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                                        float startAngle, float endAngle, juce::Slider& s)
{
    using namespace Colours_;
    const auto bounds = juce::Rectangle<int> (x, y, w, h).toFloat().reduced (4.0f);
    const float radius = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f;
    const auto c = bounds.getCentre();
    const float angle = startAngle + pos * (endAngle - startAngle);
    const float arcR = radius - 3.0f;

    // track
    juce::Path trackPath;
    trackPath.addCentredArc (c.x, c.y, arcR, arcR, 0.0f, startAngle, endAngle, true);
    g.setColour (track);
    g.strokePath (trackPath, juce::PathStrokeType (4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // value arc – turns red past 100 % on the feedback knob
    const bool over = s.getProperties().contains ("redAbove") && s.getValue() > (double) s.getProperties()["redAbove"];
    juce::Path valuePath;
    valuePath.addCentredArc (c.x, c.y, arcR, arcR, 0.0f, startAngle, angle, true);
    g.setColour (s.isEnabled() ? (over ? hot : accent) : dim.withAlpha (0.4f));
    g.strokePath (valuePath, juce::PathStrokeType (4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // body
    const float bodyR = arcR - 7.0f;
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff4a3d31), c.x, c.y - bodyR,
                                             juce::Colour (0xff1d1812), c.x, c.y + bodyR, false));
    g.fillEllipse (c.x - bodyR, c.y - bodyR, bodyR * 2, bodyR * 2);
    g.setColour (juce::Colours::black.withAlpha (0.5f));
    g.drawEllipse (c.x - bodyR, c.y - bodyR, bodyR * 2, bodyR * 2, 1.0f);

    // pointer
    juce::Path ptr;
    ptr.addRoundedRectangle (-1.5f, -bodyR + 3.0f, 3.0f, bodyR * 0.55f, 1.5f);
    g.setColour (s.isEnabled() ? text : dim);
    g.fillPath (ptr, juce::AffineTransform::rotation (angle).translated (c.x, c.y));
}

void DirtLookAndFeel::drawToggleButton (juce::Graphics& g, juce::ToggleButton& b, bool highlighted, bool)
{
    using namespace Colours_;
    auto r = b.getLocalBounds().toFloat().reduced (1.0f);
    const bool on = b.getToggleState();
    g.setColour (on ? accent.withAlpha (0.9f) : panel.darker (0.3f));
    g.fillRoundedRectangle (r, 5.0f);
    g.setColour (highlighted ? accent : panelEdge);
    g.drawRoundedRectangle (r, 5.0f, 1.0f);
    g.setColour (on ? bg : text);
    g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
    g.drawText (b.getButtonText(), r, juce::Justification::centred);
}

// =============================================================================================
Knob::Knob (juce::AudioProcessorValueTreeState& state, const juce::String& paramId, const juce::String& title)
{
    label.setText (title.toUpperCase(), juce::dontSendNotification);
    label.setJustificationType (juce::Justification::centred);
    label.setFont (juce::FontOptions (11.5f, juce::Font::bold));
    label.setColour (juce::Label::textColourId, Colours_::dim);
    slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    slider.setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
    slider.setColour (juce::Slider::textBoxTextColourId, Colours_::text);
    slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 84, 18);
    slider.setDoubleClickReturnValue (true, state.getParameter (paramId)->convertFrom0to1 (
                                                state.getParameter (paramId)->getDefaultValue()));
    addAndMakeVisible (slider);
    addAndMakeVisible (label);
    attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, paramId, slider);
}

void Knob::resized()
{
    auto r = getLocalBounds();
    label.setBounds (r.removeFromTop (16));
    slider.setBounds (r);
}

// =============================================================================================
DirtEchoEditor::DirtEchoEditor (DirtEchoProcessor& p)
    : AudioProcessorEditor (p), proc (p),
      input     (p.apvts, ParamID::input,     "Input"),
      drive     (p.apvts, ParamID::drive,     "Drive"),
      time      (p.apvts, ParamID::time,      "Time"),
      pingPong  (p.apvts, ParamID::pingPong,  "Ping-Pong"),
      feedback  (p.apvts, ParamID::feedback,  "Feedback"),
      burn      (p.apvts, ParamID::burn,      "Burn"),
      diffusion (p.apvts, ParamID::diffusion, "Diffusion"),
      lowCut    (p.apvts, ParamID::lowCut,    "Low Cut"),
      highCut   (p.apvts, ParamID::highCut,   "High Cut"),
      dirt      (p.apvts, ParamID::dirt,      "Dirt"),
      duck      (p.apvts, ParamID::duck,      "Duck"),
      mix       (p.apvts, ParamID::mix,       "Mix"),
      output    (p.apvts, ParamID::output,    "Output")
{
    setLookAndFeel (&lnf);

    for (auto* k : { &input, &drive, &time, &pingPong, &feedback, &burn, &diffusion,
                     &lowCut, &highCut, &dirt, &duck, &mix, &output })
        addAndMakeVisible (*k);

    feedback.slider.getProperties().set ("redAbove", 100.0);

    modeBox.addItemList ({ "Tape", "BBD" }, 1);
    modeAtt = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (p.apvts, ParamID::mode, modeBox);
    addAndMakeVisible (modeBox);

    divisionBox.addItemList (DirtEchoProcessor::divisionNames(), 1);
    divisionAtt = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (p.apvts, ParamID::division, divisionBox);
    addAndMakeVisible (divisionBox);

    syncAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (p.apvts, ParamID::sync, syncButton);
    addAndMakeVisible (syncButton);

    timeReadout.setJustificationType (juce::Justification::centred);
    timeReadout.setFont (juce::FontOptions (12.0f));
    timeReadout.setColour (juce::Label::textColourId, Colours_::accent);
    addAndMakeVisible (timeReadout);

    for (int i = 0; i < proc.getNumPrograms(); ++i)
        presetBox.addItem (proc.getProgramName (i), i + 1);
    presetBox.setTextWhenNothingSelected ("Preset");
    presetBox.onChange = [this]
    {
        const int idx = presetBox.getSelectedId() - 1;
        if (idx >= 0 && idx != proc.getCurrentProgram())
            proc.setCurrentProgram (idx);
    };
    refreshPresetBox();
    addAndMakeVisible (presetBox);

    setSize (800, 452);
    startTimerHz (30);
}

DirtEchoEditor::~DirtEchoEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

void DirtEchoEditor::refreshPresetBox()
{
    presetBox.setSelectedId (proc.getCurrentProgram() + 1, juce::dontSendNotification);
}

void DirtEchoEditor::timerCallback()
{
    const bool synced = syncButton.getToggleState();
    time.slider.setEnabled (! synced);
    divisionBox.setEnabled (synced);
    timeReadout.setText (juce::String (proc.effectiveMs.load(), 0) + " ms", juce::dontSendNotification);

    const float h = proc.heat.load();
    heatShown = juce::jmax (h, heatShown * 0.9f);
    repaint (ledArea.expanded (40, 4));
    refreshPresetBox();
}

void DirtEchoEditor::paint (juce::Graphics& g)
{
    using namespace Colours_;
    g.fillAll (bg);

    // header
    auto header = getLocalBounds().removeFromTop (60).reduced (16, 0);
    g.setColour (text);
    g.setFont (juce::FontOptions (26.0f, juce::Font::bold));
    g.drawText ("DIRT ECHO", header.removeFromLeft (180), juce::Justification::centredLeft);
    g.setColour (dim);
    g.setFont (juce::FontOptions (12.0f));
    g.drawText ("tape / bbd drive delay", header.removeFromLeft (180), juce::Justification::centredLeft);

    // heat LED: green -> amber -> red the harder the preamp is driven
    {
        const float t = juce::jlimit (0.0f, 1.0f, heatShown / 2.5f);
        const auto col = t < 0.5f ? juce::Colour (0xff6fbf4a).interpolatedWith (accent, t * 2.0f)
                                  : accent.interpolatedWith (hot, (t - 0.5f) * 2.0f);
        const auto led = ledArea.toFloat();
        g.setColour (col.withAlpha (0.25f + 0.75f * juce::jlimit (0.0f, 1.0f, heatShown)));
        g.fillEllipse (led);
        g.setColour (col.withAlpha (0.25f * juce::jlimit (0.0f, 1.0f, heatShown)));
        g.fillEllipse (led.expanded (5.0f));
        g.setColour (dim);
        g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
        g.drawText ("HEAT", ledArea.translated (-50, 0).withWidth (40), juce::Justification::centredRight);
    }

    // sections
    for (auto& s : sections)
    {
        g.setColour (panel);
        g.fillRoundedRectangle (s.bounds.toFloat(), 8.0f);
        g.setColour (panelEdge);
        g.drawRoundedRectangle (s.bounds.toFloat().reduced (0.5f), 8.0f, 1.0f);
        g.setColour (accent.withAlpha (0.85f));
        g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
        g.drawText (s.title, s.bounds.withHeight (22).reduced (12, 0), juce::Justification::centredLeft);
    }
}

void DirtEchoEditor::resized()
{
    auto r = getLocalBounds();
    auto header = r.removeFromTop (60).reduced (16, 14);
    presetBox.setBounds (header.removeFromRight (220));
    header.removeFromRight (18);
    ledArea = header.removeFromRight (16).withSizeKeepingCentre (14, 14);

    r = r.reduced (12, 0).withTrimmedBottom (12);
    sections.clear();

    constexpr int knobW = 96, knobH = 118, gap = 8;
    auto placeKnobs = [&] (juce::Rectangle<int> area, std::initializer_list<Knob*> knobs)
    {
        const int total = (int) knobs.size() * knobW;
        auto row = area.withSizeKeepingCentre (total, knobH).withY (area.getY());
        for (auto* k : knobs) k->setBounds (row.removeFromLeft (knobW));
    };
    auto makeSection = [&] (juce::Rectangle<int> b, const char* title)
    {
        sections.push_back ({ title, b });
        return b.reduced (8).withTrimmedTop (18);
    };

    // Row 1: INPUT | TIME | LOOP
    auto row1 = r.removeFromTop (204);
    {
        auto a = makeSection (row1.removeFromLeft (216), "INPUT");
        placeKnobs (a, { &input, &drive });
        modeBox.setBounds (a.removeFromBottom (26).reduced (30, 0));
    }
    row1.removeFromLeft (gap);
    {
        auto a = makeSection (row1.removeFromLeft (216), "TIME");
        placeKnobs (a, { &time, &pingPong });
        auto bottom = a.removeFromBottom (26);
        syncButton.setBounds (bottom.removeFromLeft (60).reduced (2, 0));
        timeReadout.setBounds (bottom.removeFromRight (62));
        divisionBox.setBounds (bottom.reduced (4, 0));
    }
    row1.removeFromLeft (gap);
    {
        auto a = makeSection (row1, "LOOP  -  every pass gets dirtier");
        placeKnobs (a, { &feedback, &burn, &diffusion });
    }

    r.removeFromTop (gap);
    // Row 2: TONE | OUTPUT
    auto row2 = r;
    const int half = (row2.getWidth() - gap) / 2;
    {
        auto a = makeSection (row2.removeFromLeft (half), "TONE / CHARACTER");
        placeKnobs (a, { &lowCut, &highCut, &dirt });
    }
    row2.removeFromLeft (gap);
    {
        auto a = makeSection (row2, "OUTPUT");
        placeKnobs (a, { &duck, &mix, &output });
    }
}
