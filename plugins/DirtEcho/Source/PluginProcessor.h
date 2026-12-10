#pragma once

#include "DirtEchoDSP.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

namespace ParamID
{
    inline constexpr auto input     = "input";
    inline constexpr auto drive     = "drive";
    inline constexpr auto mode      = "mode";
    inline constexpr auto time      = "time";
    inline constexpr auto sync      = "sync";
    inline constexpr auto division  = "division";
    inline constexpr auto feedback  = "feedback";
    inline constexpr auto burn      = "burn";
    inline constexpr auto dirt      = "dirt";
    inline constexpr auto lowCut    = "lowcut";
    inline constexpr auto highCut   = "highcut";
    inline constexpr auto diffusion = "diffusion";
    inline constexpr auto pingPong  = "pingpong";
    inline constexpr auto duck      = "duck";
    inline constexpr auto mix       = "mix";
    inline constexpr auto output    = "output";
}

class DirtEchoProcessor final : public juce::AudioProcessor
{
public:
    DirtEchoProcessor();

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 10.0; }

    int getNumPrograms() override;
    int getCurrentProgram() override { return currentProgram; }
    void setCurrentProgram (int) override;
    const juce::String getProgramName (int) override;
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    juce::AudioProcessorValueTreeState apvts;
    static juce::StringArray divisionNames();

    // UI feedback
    std::atomic<float> heat { 0.0f };       // preamp input level × drive (>1 = clipping hard)
    std::atomic<float> effectiveMs { 0.0f }; // delay time actually used (after tempo sync)

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    float computeDelayMs();

    dirtecho::Engine engine;
    juce::dsp::Oversampling<float> oversampling { 2, 1, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true };
    juce::AudioBuffer<float> wet, dry;
    juce::SmoothedValue<float> mixSm, outSm;
    double lastBpm = 120.0;
    int currentProgram = 0;

    struct Ptrs
    {
        std::atomic<float>* input; std::atomic<float>* drive; std::atomic<float>* mode; std::atomic<float>* time;
        std::atomic<float>* sync; std::atomic<float>* division; std::atomic<float>* feedback; std::atomic<float>* burn;
        std::atomic<float>* dirt; std::atomic<float>* lowCut; std::atomic<float>* highCut; std::atomic<float>* diffusion;
        std::atomic<float>* pingPong; std::atomic<float>* duck; std::atomic<float>* mix; std::atomic<float>* output;
    } p {};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DirtEchoProcessor)
};
