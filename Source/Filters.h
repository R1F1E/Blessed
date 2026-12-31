#pragma once
#include <juce_core/juce_core.h>
#include <array>
#include <cmath>
#if JUCE_INTEL && JUCE_64BIT
 #include <emmintrin.h>
#endif

namespace fjord
{
using Coefficients = std::array<double, 5>;

struct Biquad
{
    Coefficients c { 1, 0, 0, 0, 0 };
    double s1 = 0, s2 = 0;
    void reset() { s1 = s2 = 0; }
    double run (double x)
    {
        const auto y = c[0] * x + s1;
       #if JUCE_INTEL && JUCE_64BIT
        // Both feedback terms use the same two samples. Keep the
        // multiply/subtract order and carry only the second delay.
        const auto feed = _mm_mul_pd (_mm_loadu_pd (c.data() + 1), _mm_set1_pd (x));
        const auto feedback = _mm_mul_pd (_mm_loadu_pd (c.data() + 3), _mm_set1_pd (y));
        const auto next = _mm_sub_pd (feed, feedback);
        s1 = _mm_cvtsd_f64 (next) + s2;
        _mm_storeh_pd (&s2, next);
       #else
        s1 = c[1] * x - c[3] * y + s2;
        s2 = c[2] * x - c[4] * y;
       #endif
        return y;
    }
    float tick (float x) { return (float) run (x); }
};

struct ToneSection
{
    void set (const Coefficients& next, int samples);
    bool isIdentity() const
    {
        const auto& c = filter.c;
        return remaining == 0 && filter.s1 == 0 && filter.s2 == 0
            && c[0] == 1 && c[1] == c[3] && c[2] == c[4];
    }
    double tick (double x)
    {
        if (remaining > 0)
        {
            if (--remaining == 0)
                filter.c = target;
            else
            {
               #if JUCE_INTEL && JUCE_64BIT
                // Write the same pairs that Biquad::run reads immediately.
                filter.c[0] += step[0];
                for (size_t i = 1; i < step.size(); i += 2)
                {
                    auto* pair = filter.c.data() + i;
                    _mm_storeu_pd (pair, _mm_add_pd (_mm_loadu_pd (pair), _mm_loadu_pd (step.data() + i)));
                }
               #else
                for (size_t i = 0; i < step.size(); ++i)
                    filter.c[i] += step[i];
               #endif
            }
        }
        return filter.run (x);
    }

private:
    Biquad filter;
    Coefficients target {}, step {};
    int remaining = 0;
};

inline void ToneSection::set (const Coefficients& next, int samples)
{
    if (samples > 0 && remaining == 0 && filter.c == next) return;
    target = next;
    remaining = samples;
    if (remaining == 0)
    {
        filter.reset();
        filter.c = next;
        return;
    }
    for (size_t i = 0; i < step.size(); ++i)
        step[i] = (target[i] - filter.c[i]) / remaining;
}

inline Coefficients butterworth (double hz, double sr, bool hp)
{
    double t = std::tan (juce::MathConstants<double>::pi * std::min (hz / sr, .48));
    double scale = 1 / (1 + std::sqrt (2.0) * t + t * t);
    float b = (float) (scale * (hp ? 1 : t * t));
    return { b, hp ? -2 * b : 2 * b, b, (float) (2 * (t * t - 1) * scale),
             (float) ((1 - std::sqrt (2.0) * t + t * t) * scale) };
}

inline Coefficients bell (double frequencyHz, double sampleRate, double db, double q)
{
    const double w = 2 * juce::MathConstants<double>::pi * std::min (.47, frequencyHz / sampleRate);
    const double a = std::pow (10.0, db / 40);
    const double alpha = std::sin (w) / (2 * q);
    const double norm = 1 / (1 + alpha / a);
    const double b1 = -2 * std::cos (w) * norm;
    return { db == 0 ? 1.0 : (1 + alpha * a) * norm, b1, (1 - alpha * a) * norm,
             b1, (1 - alpha / a) * norm };
}

}
