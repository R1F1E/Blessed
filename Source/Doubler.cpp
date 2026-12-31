#include "Doubler.h"
#include "Controls.h"

namespace fjord
{
void Doubler::prepare (double rate)
{
    samplesPerMs = (float) (rate * .001);
    history.resize ((size_t) std::ceil (spreadTimes.back() * samplesPerMs) + 2);
    hpCoeff = (float) (1 - std::exp (-juce::MathConstants<double>::twoPi * 115 / rate));
    pickCoeff = (float) (1 - std::exp (-juce::MathConstants<double>::twoPi * 1000 / rate));
    fastCoeff = (float) (1 - std::exp (-1 / (.0035 * rate)));
    slowCoeff = (float) (1 - std::exp (-1 / (.024 * rate)));
    holdSamples = juce::roundToInt (.054 * rate);
    fadeLength = std::max (1, juce::roundToInt (.009 * rate));
    mix.reset (rate, .012);
    reset();
}

void Doubler::reset()
{
    std::fill (history.begin(), history.end(), 0.f);
    cursor = hold = fade = 0;
    seed = 0x7b26af15u;
    bass = pickLow = fast = slow = spreadSamples = 0;
    armed = true;
    ratios = { .28f, .92f };
    current = incoming = desired = {};
    mix.setCurrentAndTargetValue (0);
}

void Doubler::configure (bool enabled, float spreadMs, bool immediate)
{
    spreadMs = (float) spreadTimes[(size_t) nearestSpreadIndex (spreadMs)];
    spreadSamples = spreadMs * samplesPerMs;
    // Keep very short settings tight. At 12 ms the side gain reaches 0.48.
    const float target = enabled ? std::sqrt (2.f * spreadMs / (spreadMs + 12.f)) : 0.f;
    if (immediate) mix.setCurrentAndTargetValue (target);
    else mix.setTargetValue (target);
    updateTaps();
    if (immediate || mix.getCurrentValue() == 0)
    {
        current = desired;
        fade = 0;
    }
}

void Doubler::detectAttack (float dry) noexcept
{
    // Use the latency-aligned DI: the clipped signal hides most pick attacks.
    // Compare short and long envelopes above 1 kHz, independent of block size.
    pickLow += pickCoeff * (dry - pickLow);
    const float edge = std::abs (dry - pickLow);
    fast += fastCoeff * (edge - fast);
    slow += slowCoeff * (edge - slow);
    if (hold > 0) --hold;
    if (fast < .00035f || fast < 1.5f * slow) armed = true;
    else if (armed && fast > 2.25f * slow)
    {
        armed = false;
        if (hold == 0) newAttack();
    }
}

void Doubler::newAttack() noexcept
{
    // A reproducible sequence makes offline bounces repeatable. Keep both
    // offsets fixed for a sustained note to avoid a periodic chorus wobble.
    auto random = [this]
    {
        seed = 1664525u * seed + 1013904223u;
        return (float) (seed >> 8) * (1.f / 16777216.f);
    };
    ratios = { .18f + .21f * random(), .78f + .22f * random() };
    hold = holdSamples;
    updateTaps();
}

void Doubler::updateTaps() noexcept
{
    desired = { spreadSamples * ratios.early, spreadSamples * ratios.late };
    if (fade == 0 && (desired.early != current.early || desired.late != current.late))
    {
        incoming = desired;
        fade = fadeLength;
    }
}

float Doubler::read (float delay) const noexcept
{
    const int whole = (int) delay;
    int position = cursor - whole;
    if (position < 0) position += (int) history.size();
    const float a = history[(size_t) position];
    const float b = history[position == 0 ? history.size() - 1 : (size_t) position - 1];
    return a + (b - a) * (delay - whole);
}

float Doubler::difference (Pair taps) const noexcept
{
    return read (taps.late) - read (taps.early);
}

void Doubler::process (float& left, float& right, float dry) noexcept
{
    const float mid = .5f * (left + right);
    bass += hpCoeff * (mid - bass);
    history[(size_t) cursor] = mid - bass;

    const float amount = mix.getNextValue();
    if (amount > 0)
    {
        detectAttack (dry);

        float side = difference (current);
        if (fade > 0)
        {
            const float t = 1.f - (float) --fade / fadeLength;
            side += (difference (incoming) - side) * (t * t * (3.f - 2.f * t));
            if (fade == 0)
            {
                current = incoming;
                updateTaps();
            }
        }
        const float width = .48f * amount * side;
        left += width;
        right -= width;
    }
    else
    {
        pickLow = fast = slow = 0;
        armed = true;
        hold = 0;
    }
    if (++cursor == (int) history.size()) cursor = 0;
}
}
