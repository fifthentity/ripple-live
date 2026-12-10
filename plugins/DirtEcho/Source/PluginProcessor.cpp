#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace
{
// Division lengths in quarter notes, ascending. Names must match DirtEchoProcessor::divisionNames().
constexpr float kDivisionBeats[] = { 0.125f, 1.0f / 6.0f, 0.25f, 1.0f / 3.0f, 0.375f, 0.5f, 2.0f / 3.0f,
                                     0.75f,  1.0f,        4.0f / 3.0f, 1.5f,  2.0f,  3.0f, 4.0f };
constexpr int kDefaultDivision = 7; // 1/8 dotted, the dub classic

struct Preset
{
    const char* name;
    float input, drive; int mode; bool sync; int division; float timeMs;
    float feedback, burn, dirt, lowCut, highCut, diffusion, pingPong, duck, mix, output;
};

// mode: 0 = Tape, 1 = BBD. Percent values as shown in the UI.
const Preset kPresets[] = {
    // name                         in    drv  md sync div  ms    fb   burn dirt  lc    hc     diff  pp   duck mix  out
    { "Clean Dub",                  0.f, 20.f, 0, true, 7, 375.f, 55.f, 10.f, 15.f, 150.f, 4000.f,  0.f, 60.f,  0.f, 35.f, 0.f },
    { "Hot Tape (reinfahren)",      9.f, 70.f, 0, true, 7, 375.f, 65.f, 35.f, 40.f, 180.f, 3200.f, 10.f, 40.f, 20.f, 35.f, -3.f },
    { "Hypnotic BBD",               4.f, 50.f, 1, true, 5, 250.f, 72.f, 30.f, 35.f, 200.f, 2600.f, 15.f, 80.f,  0.f, 30.f, 0.f },
    { "Burning Loop",               6.f, 60.f, 0, true, 8, 500.f, 88.f, 85.f, 30.f, 250.f, 3000.f,  0.f, 50.f, 10.f, 30.f, 0.f },
    { "Dub Chord Wash",             3.f, 35.f, 0, true, 10, 750.f, 80.f, 25.f, 30.f, 300.f, 3500.f, 70.f, 70.f, 35.f, 40.f, 0.f },
    { "Return Send (100% wet)",     0.f, 40.f, 0, true, 7, 375.f, 60.f, 20.f, 25.f, 180.f, 3800.f,  5.f, 60.f,  0.f, 100.f, 0.f },
    { "Spin Out (>100%)",           6.f, 55.f, 0, true, 7, 375.f, 105.f, 50.f, 45.f, 200.f, 3000.f,  0.f, 50.f,  0.f, 35.f, -4.f },
    { "Dark Modular BBD",           8.f, 80.f, 1, true, 4, 280.f, 78.f, 55.f, 50.f, 220.f, 1800.f, 25.f, 90.f, 15.f, 35.f, -3.f },
};
constexpr int kNumPresets = (int) (sizeof (kPresets) / sizeof (kPresets[0]));

juce::NormalisableRange<float> freqRange (float lo, float hi)
{
    juce::NormalisableRange<float> r (lo, hi);
    r.setSkewForCentre (std::sqrt (lo * hi));
    return r;
}
} // namespace

juce::StringArray DirtEchoProcessor::divisionNames()
{
    return { "1/32", "1/16T", "1/16", "1/8T", "1/16D", "1/8", "1/4T", "1/8D", "1/4", "1/2T", "1/4D", "1/2", "1/2D", "1/1" };
}

juce::AudioProcessorValueTreeState::ParameterLayout DirtEchoProcessor::createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout l;

    auto pct = [] (const char* id, const char* name, float max, float def)
    {
        return std::make_unique<AudioParameterFloat> (ParameterID { id, 1 }, name, NormalisableRange<float> (0.0f, max, 0.1f), def,
                                                      AudioParameterFloatAttributes().withLabel ("%")
                                                          .withStringFromValueFunction ([] (float v, int) { return String (v, 0) + " %"; }));
    };
    auto db = [] (const char* id, const char* name, float lo, float hi, float def)
    {
        return std::make_unique<AudioParameterFloat> (ParameterID { id, 1 }, name, NormalisableRange<float> (lo, hi, 0.1f), def,
                                                      AudioParameterFloatAttributes().withLabel ("dB")
                                                          .withStringFromValueFunction ([] (float v, int) { return (v > 0 ? "+" : "") + String (v, 1) + " dB"; }));
    };
    auto hz = [] (const char* id, const char* name, float lo, float hi, float def)
    {
        return std::make_unique<AudioParameterFloat> (ParameterID { id, 1 }, name, freqRange (lo, hi), def,
                                                      AudioParameterFloatAttributes().withLabel ("Hz")
                                                          .withStringFromValueFunction ([] (float v, int) {
                                                              return v >= 1000 ? String (v / 1000.0f, 1) + " kHz" : String (v, 0) + " Hz"; }));
    };

    l.add (db ("input", "Input", -24.0f, 24.0f, 0.0f));
    l.add (pct ("drive", "Drive", 100.0f, 30.0f));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "mode", 1 }, "Mode", StringArray { "Tape", "BBD" }, 0));

    NormalisableRange<float> timeRange (1.0f, 2000.0f, 0.1f);
    timeRange.setSkewForCentre (300.0f);
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "time", 1 }, "Time", timeRange, 375.0f,
                                                  AudioParameterFloatAttributes().withLabel ("ms")
                                                      .withStringFromValueFunction ([] (float v, int) { return String (v, 0) + " ms"; })));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "sync", 1 }, "Sync", true));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "division", 1 }, "Division", divisionNames(), kDefaultDivision));

    l.add (pct ("feedback", "Feedback", 110.0f, 55.0f));
    l.add (pct ("burn", "Burn", 100.0f, 20.0f));
    l.add (pct ("dirt", "Dirt", 100.0f, 25.0f));
    l.add (hz ("lowcut", "Low Cut", 20.0f, 2000.0f, 150.0f));
    l.add (hz ("highcut", "High Cut", 800.0f, 18000.0f, 4500.0f));
    l.add (pct ("diffusion", "Diffusion", 100.0f, 0.0f));
    l.add (pct ("pingpong", "Ping-Pong", 100.0f, 50.0f));
    l.add (pct ("duck", "Duck", 100.0f, 0.0f));
    l.add (pct ("mix", "Mix", 100.0f, 35.0f));
    l.add (db ("output", "Output", -24.0f, 12.0f, 0.0f));
    return l;
}

DirtEchoProcessor::DirtEchoProcessor()
    : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "DirtEcho", createLayout())
{
    auto get = [this] (const char* id) { return apvts.getRawParameterValue (id); };
    p = { get (ParamID::input), get (ParamID::drive), get (ParamID::mode), get (ParamID::time),
          get (ParamID::sync), get (ParamID::division), get (ParamID::feedback), get (ParamID::burn),
          get (ParamID::dirt), get (ParamID::lowCut), get (ParamID::highCut), get (ParamID::diffusion),
          get (ParamID::pingPong), get (ParamID::duck), get (ParamID::mix), get (ParamID::output) };
}

bool DirtEchoProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet(), out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo()) return false;
    if (in != juce::AudioChannelSet::mono() && in != juce::AudioChannelSet::stereo()) return false;
    return ! (in == juce::AudioChannelSet::stereo() && out == juce::AudioChannelSet::mono());
}

void DirtEchoProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    const int maxBlock = juce::jmax (32, samplesPerBlock);
    oversampling.reset();
    oversampling.initProcessing ((size_t) maxBlock);
    engine.prepare (sampleRate * 2.0);
    wet.setSize (2, maxBlock);
    dry.setSize (2, maxBlock);
    mixSm.reset (sampleRate, 0.03);
    outSm.reset (sampleRate, 0.03);
    mixSm.setCurrentAndTargetValue (p.mix->load() * 0.01f);
    outSm.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (p.output->load()));
    setLatencySamples (0); // the wet path is an echo anyway; keep dry untouched and latency-free
}

float DirtEchoProcessor::computeDelayMs()
{
    if (p.sync->load() > 0.5f)
    {
        if (auto* ph = getPlayHead())
            if (auto pos = ph->getPosition())
                if (auto bpm = pos->getBpm())
                    if (*bpm > 1.0) lastBpm = *bpm;

        const int idx = juce::jlimit (0, (int) std::size (kDivisionBeats) - 1, (int) p.division->load());
        return juce::jlimit (1.0f, 4900.0f, (float) (60000.0 / lastBpm) * kDivisionBeats[idx]);
    }
    return p.time->load();
}

void DirtEchoProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const int numIn = getTotalNumInputChannels(), numOut = getTotalNumOutputChannels();
    const int n = buffer.getNumSamples();
    for (int ch = numIn; ch < numOut; ++ch) buffer.clear (ch, 0, n);
    if (numIn == 0 || n == 0) return;

    const float delayMs = computeDelayMs();
    effectiveMs.store (delayMs);

    dirtecho::Params dp;
    dp.inputGain = juce::Decibels::decibelsToGain (p.input->load());
    dp.drive     = p.drive->load() * 0.01f;
    dp.mode      = p.mode->load() > 0.5f ? dirtecho::Mode::BBD : dirtecho::Mode::Tape;
    dp.timeMs    = delayMs;
    dp.feedback  = p.feedback->load() * 0.01f;
    dp.burn      = p.burn->load() * 0.01f;
    dp.dirt      = p.dirt->load() * 0.01f;
    dp.lowCutHz  = p.lowCut->load();
    dp.highCutHz = p.highCut->load();
    dp.diffusion = p.diffusion->load() * 0.01f;
    dp.pingPong  = p.pingPong->load() * 0.01f;
    dp.duck      = p.duck->load() * 0.01f;
    engine.setParams (dp);
    mixSm.setTargetValue (p.mix->load() * 0.01f);
    outSm.setTargetValue (juce::Decibels::decibelsToGain (p.output->load()));

    const int maxBlock = wet.getNumSamples();
    for (int start = 0; start < n; start += maxBlock)
    {
        const int len = juce::jmin (maxBlock, n - start);
        const float* inL = buffer.getReadPointer (0, start);
        const float* inR = buffer.getReadPointer (numIn > 1 ? 1 : 0, start);
        for (int c = 0; c < 2; ++c)
        {
            dry.copyFrom (c, 0, c == 0 ? inL : inR, len);
            wet.copyFrom (c, 0, c == 0 ? inL : inR, len);
        }

        juce::dsp::AudioBlock<float> block (wet.getArrayOfWritePointers(), 2, (size_t) len);
        auto up = oversampling.processSamplesUp (block);
        float* uL = up.getChannelPointer (0);
        float* uR = up.getChannelPointer (1);
        for (size_t i = 0; i < up.getNumSamples(); ++i)
            engine.process (uL[i], uR[i]);
        oversampling.processSamplesDown (block);

        const float* wL = wet.getReadPointer (0);
        const float* wR = wet.getReadPointer (1);
        const float* dL = dry.getReadPointer (0);
        const float* dR = dry.getReadPointer (1);
        float* oL = buffer.getWritePointer (0, start);
        float* oR = numOut > 1 ? buffer.getWritePointer (1, start) : nullptr;
        for (int i = 0; i < len; ++i)
        {
            const float m = mixSm.getNextValue(), g = outSm.getNextValue();
            const float dg = std::cos (m * juce::MathConstants<float>::halfPi);
            const float wg = std::sin (m * juce::MathConstants<float>::halfPi);
            const float l = g * (dg * dL[i] + wg * wL[i]);
            const float r = g * (dg * dR[i] + wg * wR[i]);
            if (oR != nullptr) { oL[i] = l; oR[i] = r; }
            else                 oL[i] = 0.5f * (l + r);
        }
    }

    // Leaky peak for the UI "heat" LED.
    const float h = engine.takeHeat();
    heat.store (juce::jmax (h, heat.load() * 0.85f));
}

// ---------------------------------------------------------------------------------------------
int DirtEchoProcessor::getNumPrograms() { return kNumPresets; }

const juce::String DirtEchoProcessor::getProgramName (int i)
{
    return juce::isPositiveAndBelow (i, kNumPresets) ? juce::String (kPresets[i].name) : juce::String();
}

void DirtEchoProcessor::setCurrentProgram (int i)
{
    if (! juce::isPositiveAndBelow (i, kNumPresets)) return;
    currentProgram = i;
    const auto& pr = kPresets[i];
    auto set = [this] (const char* id, float v)
    {
        if (auto* prm = apvts.getParameter (id))
            prm->setValueNotifyingHost (prm->convertTo0to1 (v));
    };
    set (ParamID::input, pr.input);       set (ParamID::drive, pr.drive);
    set (ParamID::mode, (float) pr.mode); set (ParamID::sync, pr.sync ? 1.0f : 0.0f);
    set (ParamID::division, (float) pr.division); set (ParamID::time, pr.timeMs);
    set (ParamID::feedback, pr.feedback); set (ParamID::burn, pr.burn);
    set (ParamID::dirt, pr.dirt);         set (ParamID::lowCut, pr.lowCut);
    set (ParamID::highCut, pr.highCut);   set (ParamID::diffusion, pr.diffusion);
    set (ParamID::pingPong, pr.pingPong); set (ParamID::duck, pr.duck);
    set (ParamID::mix, pr.mix);           set (ParamID::output, pr.output);
}

void DirtEchoProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto state = apvts.copyState();
    state.setProperty ("program", currentProgram, nullptr);
    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, dest);
}

void DirtEchoProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
        if (xml->hasTagName (apvts.state.getType()))
        {
            auto state = juce::ValueTree::fromXml (*xml);
            currentProgram = state.getProperty ("program", 0);
            apvts.replaceState (state);
        }
}

juce::AudioProcessorEditor* DirtEchoProcessor::createEditor() { return new DirtEchoEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new DirtEchoProcessor(); }
