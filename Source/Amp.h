#pragma once
#include "Common.h"
#include "Engine.h"

namespace fjord
{
class AmpProcessor final : public StereoEffect, private juce::Timer
{
public:
    enum class InputSource { mono1, mono2, stereoPair, monoSum };
    AmpProcessor();
    ~AmpProcessor() override { stopTimer(); }
    bool standalone() const { return wrapperType == wrapperType_Standalone; }
    InputSource getInputSource() const { return inputSource.load(); }
    void selectInputSource (InputSource);
    bool lowLatency() const { return liveEnabled.load(); }
    void setLowLatency (bool enabled);
    Engine::Timing timingFor (const Settings&) const;
    bool hasSingleInput() const { return singleInput.load(); }
    bool hasStereoOutput() const { return stereoOutput.load(); }
    // Owned by the standalone application and accessed on the message thread.
    struct Interface
    {
        juce::String description, warning;
        int first = 1, second = 2;
        std::function<void()> settings, retry, saveInput;
    } audioInterface;
    void prepareToPlay (double sr, int) override;
    void releaseResources() override {}
    void reset() override;
    void processBlock (Samples&, juce::MidiBuffer&) override;
    void processBlockBypassed (Samples&, juce::MidiBuffer&) override;
    double getTailLengthSeconds() const override
    {
        if (! isSheep() || params[verbOn]->getValue() < .5f || params[verbMix]->getValue() < .005f) return .4;
        return .18 + 1.2 * physical (verbDecay, params[verbDecay]->getValue());
    }
    juce::AudioProcessorEditor* createEditor() override;
    juce::AudioProcessorParameter* getBypassParameter() const override { return params[bypass]; }
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    void setValue (int index, float value);
    Settings parameterValues() const;
    bool isSheep() const { return params[voiceMode]->getValue() >= .5f; }
    void restoreDefaults();
    bool usingB() const { return bankB.load(); }
    bool switchSound (bool useB);
    void copySound();
    bool loadCab (const juce::File&);
    void resetCab();
    bool openPreset (const juce::File&);
    bool savePreset (const juce::File&);
    bool loadTone (const juce::File&);
    juce::String presetName() const;
    juce::String cabName() const;
    juce::String profileName() const;
    void learnTone();
    void clearTone();
    bool setReference (const ToneCurve& target, const juce::String& name, unsigned expectedRevision);
    bool learnReference();
    void clearReference();
    juce::String referenceName() const;

    std::array<juce::RangedAudioParameter*, controlCount> params {};
    Engine engine;
    std::atomic<int> uiRevision { 0 };
    std::atomic<bool> editDI { false };

private:
    void timerCallback() override;
    void refreshHostLatency();
    bool routeMonoInput (Samples&, Settings&) const;
    void render (Samples&, bool hostBypass);
    bool restore (const juce::ValueTree&, bool notify);
    bool loadAfx (const juce::ValueTree& tree, bool toneOnly);
    bool applyCab (const juce::MemoryBlock&, const juce::String& name);
    juce::ValueTree snapshot() const;
    mutable juce::CriticalSection stateLock;
    juce::String presetLabel { "Default" }, profileLabel, irLabel, referenceLabel;
    juce::MemoryBlock irBytes;
    juce::AudioFormatManager formats;
    juce::ValueTree alternate;
    std::atomic<bool> bankB { false };
    std::atomic<InputSource> inputSource { InputSource::mono1 };
    std::atomic<bool> liveEnabled { false };
    std::atomic<bool> singleInput { false };
    std::atomic<bool> stereoOutput { true };
};
}
