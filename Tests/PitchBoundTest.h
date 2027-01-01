#pragma once
#include "Pitch.h"
#include <limits>
#include <stdexcept>

namespace fjord
{
struct PitchBoundTest
{
    static void run()
    {
        juce::Random random (19371);
        for (int rate : { 44100, 48000, 96000, 192000 })
        {
            PitchShifter p;
            p.prepare (rate, juce::roundToInt (.0075 * rate));
            for (int pattern = 0; pattern < 5; ++pattern)
            {
                p.reset();
                for (int i = 0; i < p.mask + p.window / 2; ++i)
                {
                    const float noise = random.nextFloat() - .5f;
                    const float x = pattern == 0 ? 0.f : pattern == 1 ? noise :
                                    pattern == 2 ? (float) i / p.mask :
                                    pattern == 3 ? std::sin (.02f * i) : noise * 1.e-7f;
                    p.prime (x);
                }
                for (int limit : { p.history, p.fastHistory })
                    for (bool up : { false, true })
                    {
                        const int base = up ? p.lookahead : 0;
                        const int origin = up ? p.window - base : limit - p.window + 3;
                        const int last = up ? limit : limit - p.window;
                        if (! up && origin <= last) continue;
                        const auto* ref = p.windowAt (origin + base);
                        float best = std::numeric_limits<float>::max();
                        int winner = p.window;
                        for (int lag = p.window; lag <= last; ++lag)
                        {
                            const auto* other = p.windowAt (base + lag);
                            float error = 0;
                            for (int j = 0; j < p.window; ++j)
                            {
                                const float d = ref[j] - other[j];
                                error += d * d;
                            }
                            if (error < best) { best = error; winner = lag; }
                        }
                        if (p.findSplice ((float) origin, base, up, limit) != winner - origin)
                            throw std::runtime_error ("Pitch window bound rejected the winning lag");
                    }
            }
        }
    }
};
}
