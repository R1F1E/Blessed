#include "Pitch.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace fjord
{
void PitchTrigger::prepare (double sampleRate)
{
    hop = std::max (2, (int) (sampleRate * .002));
    const int order = std::clamp (juce::roundToInt (std::log2 (sampleRate * 512 / 48000)), 7, 11);
    fft = juce::dsp::FFT (order);
    const int n = fft.getSize();
    history.resize ((size_t) n);
    spectrum.resize ((size_t) n * 2);
    window.resize ((size_t) n);
    for (int i = 0; i < n; ++i)
        window[(size_t) i] = (float) (.5 - .5 * std::cos (juce::MathConstants<double>::twoPi * i / n));
    firstBin = std::clamp ((int) (1000 * n / sampleRate), 1, n / 2 - 1);
    lastBin = std::clamp ((int) (5000 * n / sampleRate), firstBin, n / 2);
    reset();
}

void PitchTrigger::reset()
{
    counter = 4;
    cursor = quietFrames = 0;
    previous = earlier = 0;
    armed = true;
    std::fill (history.begin(), history.end(), 0.f);
}

float PitchTrigger::bandEnergy()
{
    // The frame is aligned to the pitch clock. Zero the final three Hann
    // samples that would require looking ahead past the current callback.
    const int n = fft.getSize();
    const int start = (cursor + 3) & (n - 1);
    const int first = std::min (n - 3, n - start);
    juce::FloatVectorOperations::multiply (spectrum.data(), history.data() + start, window.data(), first);
    if (first < n - 3)
        juce::FloatVectorOperations::multiply (spectrum.data() + first, history.data(), window.data() + first, n - 3 - first);
    std::fill (spectrum.begin() + n - 3, spectrum.begin() + n, 0.f);
    fft.performRealOnlyForwardTransform (spectrum.data(), true);

    // Only 1-5 kHz contributes to the attack detector. Compute magnitudes
    // in that band and compress them so one harmonic cannot mask the pick.
    float sum = 0;
    for (int i = firstBin; i <= lastBin; ++i)
    {
        const juce::dsp::Complex<float> bin { spectrum[2 * i], spectrum[2 * i + 1] };
        sum += std::sqrt (std::abs (bin));
    }
    const float mean = sum / (lastBin - firstBin + 1);
    return mean * mean;
}

bool PitchTrigger::tick (float input, bool enabled)
{
    history[(size_t) cursor] = input;
    cursor = (cursor + 1) & (fft.getSize() - 1);
    if (++counter <= hop) return false;
    counter = 1;
    if (! enabled)
    {
        armed = true;
        previous = earlier = 0;
        quietFrames = 0;
        return false;
    }
    const float level = bandEnergy();
    if (level < .004f)
    {
        if (quietFrames < 5) ++quietFrames;
        if (quietFrames >= 5) armed = true;
    }
    else
        quietFrames = 0;
    const bool hit = armed && previous >= .01f && previous > earlier && previous >= level;
    if (hit) armed = false;
    earlier = previous;
    previous = level;
    return hit;
}

void PitchShifter::prepare (double sampleRate, int lookaheadSamples)
{
    rate = sampleRate;
    lookahead = lookaheadSamples;
    window = (int) (.003 * rate) + 1;
    history = juce::roundToInt (.080 * rate) + 1;
    fastHistory = juce::roundToInt (.032 * rate) + 1;
    const int size = juce::nextPowerOfTwo (history + lookahead + 6 * window + 8);
    mask = size - 1;
    ring.resize ((size_t) size);
    // Duplicate the start so the search loop never branches at the ring wrap.
    keys.resize ((size_t) (size + window));
    prefix.resize ((size_t) size);
    pole = std::exp (-juce::MathConstants<double>::twoPi * 20.0 / rate);
    reset();
}

void PitchShifter::reset()
{
    std::fill (ring.begin(), ring.end(), 0.f);
    std::fill (keys.begin(), keys.end(), 0.f);
    std::fill (prefix.begin(), prefix.end(), 0.0);
    main = {};
    octave = {};
    cursor = 0;
    receivedAttack = false;
    sinceAttack = history;
    low = previousInput = 0;
}

void PitchShifter::store (float input)
{
    cursor = (cursor + 1) & mask;
    ring[(size_t) cursor] = input;
    // Matching this low-frequency contour favours fundamental alignment.
    const double target = .81831 * input + .18169 * previousInput;
    previousInput = input;
    low += (1 - pole) * (target - low);
    keys[(size_t) cursor] = (float) low;
    prefix[(size_t) cursor] = prefix[(size_t) ((cursor - 1) & mask)] + keys[(size_t) cursor];
    if (cursor < window)
        keys[(size_t) (cursor + mask + 1)] = (float) low;
}

const float* PitchShifter::windowAt (int delay) const
{
    return keys.data() + ((cursor - delay) & mask);
}

double PitchShifter::prefixBefore (int delay) const
{
    return prefix[(size_t) ((cursor - delay - 1) & mask)];
}

float PitchShifter::read (float delay) const
{
    const int offset = (int) std::floor (delay);
    const float u = delay - (float) offset;
    const int pos = cursor - offset;
    const float b = ring[(size_t) (pos & mask)];
    if (u == 0.f) return b; // Exact octave shifts often land on whole samples.
    const float a = ring[(size_t) ((pos + 1) & mask)];
    const float c = ring[(size_t) ((pos - 1) & mask)];
    const float d = ring[(size_t) ((pos - 2) & mask)];
    const float m = .5f * (c - a), n = .5f * (d - b);
    const float delta = c - b;
    return b + u * (m + u * (3 * delta - 2 * m - n + u * (m + n - 2 * delta)));
}

int PitchShifter::findSplice (float lag, int previewSamples, bool up, int searchLimit) const
{
    const int origin = (int) std::floor (lag);
    int last = up ? searchLimit : searchLimit - window;
    if (up) last = std::min (last, sinceAttack + lookahead);
    if (! up && origin <= last)
        return 0;
    if (last < window) return window - origin;

    // Delay is relative to the latency-compensated output timeline. The
    // search itself only reads samples that have already arrived.
    const int referenceDelay = std::max (window - 1, previewSamples + (int) lag);
    const auto* reference = windowAt (referenceDelay);
    const auto referenceStart = prefixBefore (referenceDelay);
    const auto referenceSum = prefixBefore (referenceDelay - window) - referenceStart;
    // A monotone contour can otherwise tighten the cutoff at every lag.
    // Only use the far endpoint as an upper bound, never as a tie-breaker.
    const auto* farEnd = windowAt (previewSamples + last);
    float ceiling = 0;
    for (int i = 0; i < window; ++i)
    {
        const auto d = reference[i] - farEnd[i];
        ceiling += d * d;
    }
    // Tighten the mean bound for similar contours. Disjoint equal-length
    // intervals may omit a few end samples, which only lowers the bound.
    constexpr int segments = 16;
    const int length = window / segments;
    double sums[segments];
    for (int k = 0; k < segments; ++k)
        sums[k] = prefixBefore (referenceDelay - (k + 1) * length)
                - prefixBefore (referenceDelay - k * length);
    const auto tooFar = [&] (int delay, float limit, double start)
    {
        double error = 0;
        for (int k = 0; k < segments; ++k)
        {
            const double difference = sums[k] - (prefixBefore (delay - (k + 1) * length)
                                                - prefixBefore (delay - k * length));
            error += difference * difference;
        }
        // Leave slack for the ordered float sum and cancellation in
        // differences of long-running double prefix sums.
        const double slack = (1 + std::abs (start) + std::abs (referenceStart)) * 1.e-10;
        return error > (double) limit * (length + .05) + slack * slack;
    };
    const int q1 = window / 4, q2 = window / 2, q3 = 3 * window / 4;
    const auto first = prefixBefore (referenceDelay - q1) - referenceStart;
    const auto middle = prefixBefore (referenceDelay - q2) - referenceStart;
    const auto third = prefixBefore (referenceDelay - q3) - referenceStart;
    float best = std::numeric_limits<float>::max();
    int bestLag = window;
    for (int candidate = window; candidate <= last; ++candidate)
    {
        // Cauchy-Schwarz gives a lower bound on the full squared error.
        // Reject a candidate in constant time when it cannot win.
        const int delay = previewSamples + candidate;
        const double start = prefixBefore (delay);
        const double delta = referenceSum - (prefixBefore (delay - window) - start);
        if (delta * delta > (double) best * (window + .01)) continue;
        if (candidate != last && tooFar (delay, std::min (ceiling, best), start)) continue;

        // Similar means can hide a poor match between opposite wave slopes.
        // Bound each quarter separately before doing a sample-by-sample scan.
        // Use the longest interval as a common divisor, allowing for float
        // summation error. The final comparison uses the full squared error.
        const double a = first - (prefixBefore (delay - q1) - start);
        const double b = middle - (prefixBefore (delay - q2) - start);
        const double c = third - (prefixBefore (delay - q3) - start);
        const double bound = a * a + (b - a) * (b - a) + (c - b) * (c - b) + (delta - c) * (delta - c);
        if (bound > (double) best * (window - q3 + .05)) continue;

        const auto* other = windowAt (delay);
        float error = 0;
        int i = 0;
        // The error can only increase. Check the cutoff every four terms
        // while retaining the original order of the additions.
        for (; i + 4 <= window && error < best; i += 4)
        {
            for (int j = i; j < i + 4; ++j)
            {
                const float difference = reference[j] - other[j];
                error += difference * difference;
            }
        }
        for (; i < window && error < best; ++i)
        {
            const float difference = reference[i] - other[i];
            error += difference * difference;
        }
        if (error < best)
        {
            best = error;
            bestLag = candidate;
            if (best == 0) break;
        }
    }
    return bestLag - origin;
}

void PitchShifter::Head::crossfadeTo (float position, int length)
{
    newLag = position;
    remaining = crossfadeLength = std::max (1, length);
    cooldown = remaining + 1;
}

void PitchShifter::Head::startVoice (float ratio, double rate)
{
    // The onset clock begins four samples ahead of the audio callback.
    lag = 4 * (1 - ratio);
    if (ratio < 1) lag += (float) (rate * .0005) * ratio;
    newLag = lag;
    remaining = cooldown = 0;
}

std::pair<float, float> PitchShifter::tick (float input, float ratio, float octaveRatio,
                                             bool preview, bool onset, bool fast)
{
    store (input);
    if (sinceAttack < history) ++sinceAttack;
    if (onset)
    {
        if (! receivedAttack)
        {
            if (ratio < 1) main.cooldown = 0;
            if (octaveRatio < 1) octave.cooldown = 0;
        }
        sinceAttack = 0;
        receivedAttack = true;
    }
    // The dry path still records the pitch history for the next attack.
    // With both read heads at unison neither needs a splice or interpolation.
    if (ratio == 1 && octaveRatio == 1 && ! preview)
    {
        main.pendingAttack = octave.pendingAttack = false;
        main.previousRatio = octave.previousRatio = 1;
        return { input, input };
    }
    return { render (main, input, ratio, preview, onset, fast),
             render (octave, input, octaveRatio, preview, onset, fast) };
}

float PitchShifter::render (Head& head, float input, float ratio, bool preview, bool onset, bool fast)
{
    if (ratio == 1)
    {
        head.pendingAttack = false;
        head.previousRatio = ratio;
        // With Whammy at +12 the lower voice is unison, but its input
        // still arrives ahead of the compensated upper voice.
        return preview ? read ((float) lookahead) : input;
    }

    const bool up = ratio > 1;
    if (head.previousRatio == 1 || (head.previousRatio > 1) != up)
        head.startVoice (ratio, rate);
    else if (fast && head.previousRatio != ratio)
        head.crossfadeTo (0, juce::roundToInt (rate * .0005));
    head.previousRatio = ratio;
    const int base = preview ? lookahead : 0;
    // Finish the current splice before anchoring the new pick attack. Cutting
    // across an active fade can both click and leave the read head out of phase.
    head.pendingAttack = head.pendingAttack || onset;
    if (head.pendingAttack && head.cooldown == 0)
    {
        head.pendingAttack = false;
        const auto attack = (float) (rate * .0005);
        const float target = (float) sinceAttack + attack * ratio;
        if (head.lag > target)
            head.crossfadeTo (target, juce::roundToInt (attack));
    }
    // Bound how far a read head can drift into the past, even for a held
    // interval. Both search modes use the same host compensation.
    const int searchLimit = fast ? fastHistory : history;
    if (head.cooldown == 0 && (up ? head.lag <= window - lookahead : head.lag >= searchLimit - lookahead))
    {
        const int length = juce::roundToInt ((float) window / ratio + .00001f);
        const int hop = findSplice (head.lag, base, up, searchLimit);
        if (hop == 0)
            head.cooldown = length + 1;
        else
            head.crossfadeTo (head.lag + (float) hop, length);
    }

    float result = read (std::max (1.f, (float) base + head.lag));
    const float step = 1 - ratio;
    head.lag += step;
    if (head.remaining > 0)
    {
        const float weight = (float) (head.crossfadeLength - head.remaining + 1) / (float) head.crossfadeLength;
        const float other = read (std::max (1.f, (float) base + head.newLag));
        result += weight * (other - result);
        head.newLag += step;
        if (--head.remaining == 0) head.lag = head.newLag;
    }
    if (head.cooldown > 0) --head.cooldown;
    return result;
}
}
