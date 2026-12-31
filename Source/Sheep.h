#pragma once
#include "Controls.h"
#include "Doubler.h"
#include "Filters.h"
#include <complex>

namespace fjord
{
// The EQ plot and the two audio voices use the same filters. The bridge
// and soundboard are parallel paths, so their phases matter in the plot.
struct NylonResponse
{
    using Wood = std::array<Coefficients, 11>;
    using Pickup = std::array<Coefficients, 6>;
    using Tone = std::array<Coefficients, 4>;
    Wood wood;
    Pickup pickup;
    Tone tone;
    float amount = 0, woodGain = 0, bridgeGain = 0;
    bool enabled = true;

    struct Transfer
    {
        std::complex<double> wood, pickup, tone;
    };

    void updateMix (const Settings&);
    void configure (double sampleRate, const Settings&);
    Transfer transferAt (std::complex<double> z) const;
    double gain (const Transfer&) const;
};

class Sheep
{
public:
    void prepare (double sampleRate, int channels);
    void reset();
    void configure (const Settings&);
    void process (juce::AudioBuffer<float>& audio, int count, int inputVoices);
    float reductionDb() const { return compressor.reduction * compressor.mix.getCurrentValue(); }

private:
    using Ramp = juce::SmoothedValue<float>;

    struct StringVoice
    {
        std::array<ToneSection, std::tuple_size_v<NylonResponse::Wood>> wood;
        std::array<Biquad, std::tuple_size_v<NylonResponse::Pickup>> pickup;
        std::array<ToneSection, std::tuple_size_v<NylonResponse::Tone>> tone;
        float energy = 0, reduction = 0, edgeLow = 0;
        bool neutralTone = true;
        void set (const NylonResponse&, int ramp);
        float tick (float sample, const Sheep&, float amount, float woodGain, float bridgeGain, float softness);
    };

    // A reset invalidates history without clearing a long delay in the callback.
    struct Delay
    {
        void prepare (int length);
        void clear() { cursor = valid = 0; }
        void push (float value);
        float past (int samples) const;
        float tap (float samples) const;
        std::vector<float> data;
        int cursor = 0, valid = 0;
    };

    struct Compressor
    {
        Ramp mix, makeup;
        float threshold = 0, slope = 0, attack = 0, release = 0, reduction = 0;
        float detector = 0, detectorSpeed = 0, kneeStart = 0;
        void set (double rate, const Settings&, bool first);
        float gain (float level);
    };

    struct Chorus
    {
        Delay history[2];
        Ramp mix, dryGain, centre, excursion, width, increment;
        double phase = 0;
        void advancePhase();
        void prepare (double rate);
        void reset();
        void set (double rate, const Settings&, bool first);
        void process (float& left, float& right, bool stereoOut);
    };

    struct Room
    {
        // Each diffuser and feedback line reads exactly one full cycle back.
        // Only the first wrap after reset needs to mark the history as valid.
        struct FixedDelay
        {
            void prepare (int length) { data.resize ((size_t) std::max (2, length)); }
            void clear() { cursor = 0; primed = false; }
            float oldest() const { return primed ? data[cursor] : 0.f; }
            void push (float sample)
            {
                data[cursor++] = sample;
                if (cursor == data.size())
                {
                    cursor = 0;
                    primed = true;
                }
            }
            std::vector<float> data;
            size_t cursor = 0;
            bool primed = false;
        };
        struct Input
        {
            Delay pre;
            std::array<FixedDelay, 3> diffusion;
            float low = 0;
            float diffuse (float sample, float delay, float highPass);
        };
        std::array<FixedDelay, 8> network;
        std::array<float, 8> damped {}, gains {};
        std::array<Ramp, 8> feedback;
        bool changingDecay = false;
        std::array<Input, 2> inputs;
        Ramp mix, dryGain, preDelay, damping, width;
        float highPass = 0;
        void setDecay (double rate, double seconds, bool first);
        void prepare (double rate);
        void reset();
        void set (double rate, const Settings&, bool first);
        void process (float& left, float& right, bool stereoOut);
    };

    double rate = 48000;
    int channels = 2;
    bool fresh = true, waitingForInput = true;
    Settings previous {};
    NylonResponse curve;
    float pickLowPass = 0, detection = 0, attack = 0, release = 0;
    Ramp model, amount, woodGain, bridgeGain, softness;
    std::array<StringVoice, 2> strings;
    bool separateStrings = false;
    Doubler doubler;
    Compressor compressor;
    Chorus chorus;
    Room room;
};
}
