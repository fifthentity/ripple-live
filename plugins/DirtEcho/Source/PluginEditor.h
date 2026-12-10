#pragma once

#include "PluginProcessor.h"

class DirtLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    DirtLookAndFeel();
    void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos,
                           float startAngle, float endAngle, juce::Slider&) override;
    void drawToggleButton (juce::Graphics&, juce::ToggleButton&, bool highlighted, bool down) override;
};

class Knob final : public juce::Component
{
public:
    Knob (juce::AudioProcessorValueTreeState&, const juce::String& paramId, const juce::String& title);
    void resized() override;

    juce::Slider slider { juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow };
    juce::Label label;

private:
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
};

class DirtEchoEditor final : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit DirtEchoEditor (DirtEchoProcessor&);
    ~DirtEchoEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void refreshPresetBox();

    DirtEchoProcessor& proc;
    DirtLookAndFeel lnf;

    Knob input, drive, time, pingPong, feedback, burn, diffusion, lowCut, highCut, dirt, duck, mix, output;

    juce::ComboBox modeBox, divisionBox, presetBox;
    juce::ToggleButton syncButton { "Sync" };
    juce::Label timeReadout, presetLabel;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> modeAtt, divisionAtt;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> syncAtt;

    struct Section { juce::String title; juce::Rectangle<int> bounds; };
    std::vector<Section> sections;
    juce::Rectangle<int> ledArea;
    float heatShown = 0.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DirtEchoEditor)
};
