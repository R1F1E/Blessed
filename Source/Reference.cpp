#include "Engine.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <numeric>

namespace fjord
{
void ReferenceMeter::prepare (double sampleRate)
{
    // Cascading two constant-peak bandpasses limits leakage from adjacent
    // octaves. Match the physical centre frequencies at each native rate.
    minimumSamples = juce::roundToInt (.025 * sampleRate);
    for (size_t i = 0; i < bandHz.size(); ++i)
    {
        const double w = juce::MathConstants<double>::twoPi * std::min (.46, bandHz[i] / sampleRate);
        const double alpha = std::sin (w) / (2 * 1.75);
        const double norm = 1.0 / (1 + alpha);
        const Coefficients c { alpha * norm, 0, -alpha * norm, -2 * std::cos (w) * norm, (1 - alpha) * norm };
        for (auto& channel : filters)
            channel[i].first.c = channel[i].second.c = c;
    }
    reset();
}

void ReferenceMeter::reset()
{
    for (auto& channel : filters)
        for (auto& band : channel)
        {
            band.first.reset();
            band.second.reset();
        }
    energy = {};
    peak = 0;
    loudSamples = 0;
}

void ReferenceMeter::addSample (int channel, float sample) noexcept
{
    if (! std::isfinite (sample)) return;
    const float level = std::abs (sample);
    peak = std::max (peak, level);
    if (loudSamples < minimumSamples && level > .0001f) ++loudSamples;
    auto& bank = filters[(size_t) channel];
    for (size_t i = 0; i < bank.size(); ++i)
    {
        auto& band = bank[i];
        const double y = band.second.run (band.first.run (sample));
        energy[i] += y * y;
    }
}

ToneCurve ReferenceMeter::levels() const
{
    const double total = std::accumulate (energy.begin(), energy.end(), 0.);
    if (peak < .001f || loudSamples < minimumSamples || total < 1.e-8 || ! std::isfinite (total))
        return {};
    ToneCurve power {};
    for (size_t i = 0; i < power.size(); ++i) power[i] = (float) (energy[i] / total);
    return power;
}

ToneCurve ReferenceMeter::correction (const ToneCurve& target, const ToneCurve& measured)
{
    // Normalised power removes the performance length and recording gain.
    // A band that is almost absent from either take is a poor EQ target.
    ToneCurve db {};
    for (size_t i = 0; i < db.size(); ++i)
    {
        const float common = std::min (target[i], measured[i]);
        const float confidence = common / (common + .00008f);
        const float delta = 10.f * std::log10 ((target[i] + 1.e-9f) / (measured[i] + 1.e-9f));
        // Adjacent bells overlap. Limit each section, especially when a
        // different guitar note happens to dominate one of the two takes.
        const float scale = (i == 0 || i + 1 == db.size()) ? .76f : .6f;
        db[i] = scale * confidence * std::clamp (delta, -6.f, 6.f);
    }
    return db;
}

juce::Result ReferenceMeter::read (const juce::File& file, ToneCurve& target, juce::Thread* worker)
{
    juce::ScopedNoDenormals noDenormals;
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (! reader || reader->numChannels < 1 || reader->numChannels > 2
        || ! std::isfinite (reader->sampleRate) || reader->sampleRate < 16000 || reader->sampleRate > 384000)
        return juce::Result::fail ("Choose a mono or stereo WAV, AIFF or FLAC file");

    ReferenceMeter meter;
    meter.prepare (reader->sampleRate);
    Samples buffer ((int) reader->numChannels, 4096);
    for (juce::int64 pos = 0; pos < reader->lengthInSamples; pos += 4096)
    {
        if (worker && worker->threadShouldExit()) return juce::Result::fail ("Load cancelled");
        const int count = (int) std::min<juce::int64> (4096, reader->lengthInSamples - pos);
        if (! reader->read (&buffer, 0, count, pos, true, true))
            return juce::Result::fail ("Could not read the reference audio");
        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
        {
            const auto* x = buffer.getReadPointer (ch);
            for (int i = 0; i < count; ++i) meter.addSample (ch, x[i]);
        }
    }
    const auto levels = meter.levels();
    if (levels == ToneCurve {}) return juce::Result::fail ("Reference too quiet or too short");
    target = levels;
    return juce::Result::ok();
}
}
