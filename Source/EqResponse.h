#pragma once
#include "Engine.h"
#include <complex>

namespace fjord
{
// A steady-state view of the EQ sections. The nonlinear amplifier, IR and
// level controls are deliberately measured by the output spectrum instead.
class EqResponse
{
public:
    enum class View { total, reference, di };
    static constexpr int plotSegments = 160;

    void configure (double sampleRate, const Settings& values,
                    const ToneCapture::Profile& input, const ToneCapture::Profile& output)
    {
        bypassed = values[power] < .5f || values[bypass] >= .5f;
        sheep = values[voiceMode] >= .5f;
        if (sheep)
        {
            // NYLON and BLEND only change the weights. Retain the complex
            // response of each path so phase cancellations stay visible.
            const std::array shape { values[body], values[soften], values[sheepLow],
                                     values[sheepMid], values[sheepHigh], values[sheepPresence] };
            if (sampleRate == nylonRate && shape == previousShape)
                acoustic.updateMix (values);
            else
            {
                previousShape = shape;
                nylonRate = sampleRate;
                acoustic.configure (sampleRate, values);
                for (auto& point : nylonPlot) point.hz = -1.;
            }
            return;
        }
        if (sampleRate != rate)
        {
            rate = sampleRate;
            bank.read (rate, false);
            tone.prepare (rate);
        }
        ampEnabled = values[ampOn] >= .5f;
        if (ampEnabled)
            tone.set (values[low], values[mid], values[high], values[presence], true);
        cuts[0] = bank.cutFilter (loCut, values[loCut], rate);
        cuts[1] = bank.cutFilter (hiCut, values[hiCut], rate);
        hasDI = values[matchOn] >= .5f && input.enabled && values[amount] > 0;
        hasReference = values[matchOn] >= .5f && output.enabled
                    && values[referenceOn] >= .5f && values[referenceAmount] > 0;
        if (hasDI) inputFilters = matchFilters (input.curve, rate, values[amount], values[smooth]);
        if (hasReference)
            outputFilters = matchFilters (output.curve, rate, values[referenceAmount], values[referenceSmooth]);
    }

    double db (double frequencyHz, View view = View::total, double* beforeCutsDb = nullptr,
               size_t column = 0) const
    {
        if (beforeCutsDb) *beforeCutsDb = 0;
        const auto sampleRate = sheep ? nylonRate : rate;
        if (bypassed || sampleRate <= 0) return 0;
        auto phase = [frequencyHz, sampleRate]
        {
            return std::polar (1., -juce::MathConstants<double>::twoPi * frequencyHz / sampleRate);
        };
        const auto toDb = [] (double gain) { return 20. * std::log10 (std::max (1.e-8, gain)); };
        if (sheep)
        {
            if (view != View::total || ! acoustic.enabled) return 0;
            auto& point = nylonPlot.at (column);
            if (point.hz != frequencyHz)
            {
                point.hz = frequencyHz;
                point.transfer = acoustic.transferAt (phase());
            }
            const double gain = acoustic.gain (point.transfer);
            if (beforeCutsDb) *beforeCutsDb = toDb (std::max (.25, gain));
            return toDb (gain);
        }
        const auto z = phase();
        const auto z2 = z * z;
        auto magnitude = [&] (const Coefficients& c)
        {
            return std::abs ((c[0] + c[1] * z + c[2] * z2) / (1. + c[3] * z + c[4] * z2));
        };
        double gain = view == View::total && ampEnabled ? tone.smallSignalGain (frequencyHz) : 1.;
        if (view != View::reference && hasDI)
            for (const auto& filter : inputFilters) gain *= magnitude (filter);
        if (view != View::di && hasReference)
            for (const auto& filter : outputFilters) gain *= magnitude (filter);
        if (beforeCutsDb) *beforeCutsDb = toDb (gain);
        if (view == View::total)
            for (const auto& filter : cuts) gain *= magnitude (filter);
        return toDb (gain);
    }

private:
    struct PlotPoint
    {
        double hz = -1.;
        NylonResponse::Transfer transfer;
    };
    // Only the editor accesses this cache. A standalone frequency query
    // can reuse column zero because every slot checks its own frequency.
    mutable std::array<PlotPoint, plotSegments + 1> nylonPlot;
    std::array<float, 6> previousShape {};
    double rate = 0, nylonRate = 0;
    bool sheep = false;
    NylonResponse acoustic;
    Calibration bank;
    AmpTone tone;
    MatchFilters inputFilters {}, outputFilters {};
    std::array<Coefficients, 2> cuts {};
    bool bypassed = false, ampEnabled = false, hasDI = false, hasReference = false;
};
}
