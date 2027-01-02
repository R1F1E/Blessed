#pragma once
#include "Controls.h"
#include <juce_dsp/juce_dsp.h>

namespace fjord
{
// Parallel post-cab colour. Only the nonlinear residual makes the round trip
// through the oversampler. The direct path keeps its original timing and gain.
class WarmBand
{
public:
    void prepare (double sampleRate, int channels, int maxBlock)
    {
        rate = sampleRate;
        oversampling = std::make_unique<Resampler> ((size_t) channels, 2, Resampler::filterHalfBandPolyphaseIIR);
        oversampling->initProcessing ((size_t) maxBlock);
        residual.setSize (channels, maxBlock);
        depths.resize ((size_t) maxBlock);
        centre.reset (rate, .025);
        width.reset (rate, .025);
        depth.reset (rate, .015);
        dcRate = (float) -std::expm1 (-juce::MathConstants<double>::twoPi * 15 / rate);
        tracking = (float) -std::expm1 (-1 / (.025 * rate * 4));
        active = false;
    }

    void configure (const Settings& v, bool first)
    {
        if (first) active = false;
        if (! active && v[warmOn] < .5f) return;
        // A and B are interchangeable. Prewarp both before computing the
        // centre and bandwidth, including for narrow bands near Nyquist.
        const auto warp = [&] (int id)
        {
            const double hz = std::min (.475 * rate, (double) physical (id, v[(size_t) id]));
            return std::tan (juce::MathConstants<double>::pi * hz / rate);
        };
        const double a = warp (warmA), b = warp (warmB);
        const double g = std::sqrt (a * b);
        const double span = std::abs (b - a) / g;
        // Fade through coincident edges rather than creating an infinite-Q peak.
        const float intensity = v[warmOn] >= .5f ? .01f * physical (warmDepth, v[warmDepth]) : 0.f;
        const float target = intensity * (float) std::min (1., span * 20.);
        if (! active && target == 0) return;
        if (! active)
        {
            channels = {};
            oversampling->reset();
            depth.setCurrentAndTargetValue (first ? target : 0.f);
        }
        // Two cascaded bandpasses, each down 1.5 dB at the selected edges.
        const double k = 1.553774 * std::max (.05, span);
        if (active)
        {
            centre.setTargetValue (g);
            width.setTargetValue (k);
        }
        else
        {
            centre.setCurrentAndTargetValue (g);
            width.setCurrentAndTargetValue (k);
        }
        depth.setTargetValue (target);
        active = true;
    }

    void process (juce::AudioBuffer<float>& main, int count)
    {
        if (! active) return;
        const auto n = main.getNumChannels();
        for (int i = 0; i < count; ++i)
        {
            const double g = centre.getNextValue(), k = width.getNextValue();
            const double inv = 1 / (1 + g * (g + k));
            depths[(size_t) i] = depth.getNextValue();
            for (int ch = 0; ch < n; ++ch)
            {
                double x = main.getSample (ch, i);
                for (auto& stage : channels[(size_t) ch].filters)
                    x = stage.band (x, g, k, inv);
                residual.setSample (ch, i, (float) x);
            }
        }
        auto block = juce::dsp::AudioBlock<float> (residual).getSubBlock (0, (size_t) count);
        auto up = oversampling->processSamplesUp (block);
        for (int ch = 0; ch < n; ++ch)
        {
            auto& c = channels[(size_t) ch];
            auto* samples = up.getChannelPointer ((size_t) ch);
            for (size_t j = 0; j < up.getNumSamples(); ++j)
            {
                const float d = depths[j / 4];
                const float x = samples[j], u = x * (2.f + 36.f * d * d * d * d);
                const float inv = 1.f / std::sqrt (1.f + u * u);
                // Soft compression plus a gentle asymmetric bend for even harmonics.
                const float shaped = x * inv * (1.f + .10f * u * inv);
                // Remove the dry component by a running least-squares fit. Bound
                // makeup so pauses and pick transients cannot cause large boosts.
                c.power += tracking * (x * x - c.power);
                c.cross += tracking * (x * shaped - c.cross);
                const float projection = (c.cross + 1.e-8f) / (c.power + 1.e-8f);
                samples[j] = (shaped - projection * x) / std::max (.2f, projection);
            }
        }
        oversampling->processSamplesDown (block);
        for (int ch = 0; ch < n; ++ch)
        {
            auto& dc = channels[(size_t) ch].dc;
            for (int i = 0; i < count; ++i)
            {
                const float delta = residual.getSample (ch, i) - dc;
                dc += dcRate * delta;
                main.addSample (ch, i, depths[(size_t) i] * delta);
            }
        }
        if (depth.getCurrentValue() == 0 && ! depth.isSmoothing()) active = false;
    }

private:
    struct Stage
    {
        double s1 = 0, s2 = 0;
        double band (double x, double g, double k, double inv)
        {
            const double v = (s1 + g * (x - s2)) * inv;
            s1 = 2 * v - s1;
            s2 += 2 * g * v;
            return k * v;
        }
    };
    struct Channel
    {
        std::array<Stage, 2> filters;
        float power = 0, cross = 0, dc = 0;
    };
    using Resampler = juce::dsp::Oversampling<float>;
    std::unique_ptr<Resampler> oversampling;
    juce::AudioBuffer<float> residual;
    std::vector<float> depths;
    std::array<Channel, 2> channels {};
    juce::SmoothedValue<double, juce::ValueSmoothingTypes::Multiplicative> centre { 1. }, width { 1. };
    juce::SmoothedValue<float> depth;
    double rate = 48000;
    float dcRate = 0, tracking = 0;
    bool active = false;
};
}
