#pragma once
#include <juce_audio_utils/juce_audio_utils.h>

class StereoEffect : public juce::AudioProcessor
{
public:
    StereoEffect() : AudioProcessor (BusesProperties()
        .withInput ("Input", juce::AudioChannelSet::stereo(), true)
        .withOutput ("Output", juce::AudioChannelSet::stereo(), true)) {}

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    bool hasEditor() const override { return true; }
    double getTailLengthSeconds() const override { return 0.4; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    bool isBusesLayoutSupported (const BusesLayout& layout) const override
    {
        const auto in = layout.getMainInputChannelSet();
        const auto out = layout.getMainOutputChannelSet();
        return (in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo())
               && (in == out || out == juce::AudioChannelSet::stereo());
    }

    void expandMono (juce::AudioBuffer<float>& buffer) const
    {
        if (getTotalNumInputChannels() == 1 && buffer.getNumChannels() == 2)
            buffer.copyFrom (1, 0, buffer, 0, 0, buffer.getNumSamples());
    }
};
