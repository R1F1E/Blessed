#pragma once

#include <utility>
#include <vector>
#include <juce_dsp/juce_dsp.h>

namespace fjord
{
// Analyse pick attack before distortion. Independent clocks per channel
// allow two different performances on a double-tracked guitar bus.
class PitchTrigger
{
public:
    void prepare (double sampleRate);
    void reset();
    bool tick (float input, bool enabled);

private:
    float bandEnergy();
    juce::dsp::FFT fft { 9 };
    std::vector<float> history, window, spectrum;
    int hop = 96, counter = 0, cursor = 0, quietFrames = 0;
    int firstBin = 10, lastBin = 53;
    float previous = 0, earlier = 0;
    bool armed = true;
};

// Both returns track the same input. Only their read positions and
// crossfades are independent, so the two heads can share the search data.
class PitchShifter
{
public:
    void prepare (double sampleRate, int lookahead, int downDelay = 0);
    void reset();
    // Both directions share one history. Run both sets of heads only
    // during a crossfade through unison or across a change of direction.
    std::pair<float, float> monitor (float input, float ratio, float octaveRatio,
                                     float down, float up, bool onset, bool fast);
    // Keep an idle read head ready for a transition from unison.
    void prime (float input) { tick (input, 1.f, 1.f, false, false, false); }
    std::pair<float, float> tick (float input, float ratio, float octaveRatio,
                                  bool preview, bool onset, bool fast);

private:
    friend struct PitchSearchTest;
    struct Head
    {
        void crossfadeTo (float position, int length);
        void startVoice (float ratio, double rate);

        int remaining = 0, crossfadeLength = 1, cooldown = 0;
        bool pendingAttack = false;
        float lag = 0, newLag = 0, previousRatio = 1;
    };

    float render (Head&, float input, float ratio, bool preview, bool onset, bool fast, bool live = false);
    float read (float delay) const;
    int findSplice (float lag, int previewSamples, bool up, int searchLimit) const;
    const float* windowAt (int lag) const;
    double prefixBefore (int delay) const;
    friend struct PitchBoundTest;
    void store (float input);

    Head main, octave, rising, risingOctave;
    int quiet = 0, downDelay = 0;
    bool quietReturn = true;
    std::vector<float> ring, keys;
    std::vector<double> prefix;
    int mask = 0, cursor = 0;
    int lookahead = 0, window = 0, history = 0, fastHistory = 0, sinceAttack = 0;
    bool receivedAttack = false;
    double rate = 48000, pole = 0, low = 0, previousInput = 0;
};
}
