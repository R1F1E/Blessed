#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <cstdint>
#include <vector>

namespace fjord
{
// Extra timing differences live entirely in the side signal. The direct
// centre stays sample-aligned even when Spread changes during playback.
class Doubler
{
public:
    void prepare (double rate);
    void reset();
    bool isActive() const { return mix.isSmoothing() || mix.getCurrentValue() > 0; }
    void configure (bool enabled, float spreadMs, bool immediate);
    void process (float& left, float& right, float dry) noexcept;

private:
    struct Pair { float early = 0, late = 0; };
    void detectAttack (float dry) noexcept;
    void newAttack() noexcept;
    void updateTaps() noexcept;
    float read (float delay) const noexcept;
    float difference (Pair taps) const noexcept;

    std::vector<float> history;
    int cursor = 0, hold = 0, holdSamples = 0, fade = 0, fadeLength = 1;
    float samplesPerMs = 48, hpCoeff = 0, pickCoeff = 0, fastCoeff = 0, slowCoeff = 0;
    float bass = 0, pickLow = 0, fast = 0, slow = 0, spreadSamples = 0;
    bool armed = true;
    uint32_t seed = 0;
    Pair ratios, current, incoming, desired;
    juce::SmoothedValue<float> mix;
};
}
