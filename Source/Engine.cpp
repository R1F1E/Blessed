#include "Engine.h"
#include <BinaryData.h>
#include <mutex>
#include <numeric>
#include <type_traits>
#include <cstring>
#if JUCE_INTEL && JUCE_64BIT
 #include <emmintrin.h>
#endif

namespace fjord
{
namespace
{
constexpr std::array<double, 4> rates { 44100, 48000, 88200, 96000 };

size_t calibrationIndex (double sampleRate)
{
    return (size_t) (std::min_element (rates.begin(), rates.end(), [sampleRate] (double a, double b)
    {
        return std::abs (a - sampleRate) < std::abs (b - sampleRate);
    }) - rates.begin());
}

constexpr auto pi = juce::MathConstants<double>::pi;
inline float dbGain (float db) { return std::pow (10.0f, .05f * db); }
inline float gainDb (float gain) { return 20 * std::log10 (std::max (1e-10f, gain)); }
inline float mix (float a, float b, float w) { return a + w * (b - a); }

float requestedPitchRatio (const Settings& v)
{
    return v[pitchOn] >= .5f ? std::exp2 (physical (whammy, v[whammy]) / 12) : 1.f;
}

using Blend = juce::SmoothedValue<float>;

void setBlend (Blend& blend, float value, bool initial)
{
    if (initial) blend.setCurrentAndTargetValue (value);
    else blend.setTargetValue (value);
}

bool running (const Blend& blend)
{
    return blend.isSmoothing() || blend.getCurrentValue() > 0;
}

// Use one ramp per stereo pair. Keep the endpoints sample-exact.
void blendBlock (Samples& wet, const Samples& dry, Blend& blend, int count, int channels)
{
    for (int i = 0; i < count; ++i)
    {
        const auto w = blend.getNextValue();
        if (w >= 1.f) break;
        for (int ch = 0; ch < channels; ++ch)
            wet.setSample (ch, i, mix (dry.getSample (ch, i), wet.getSample (ch, i), w));
    }
}

inline float delaySample (float x, std::vector<float>& data, int& index)
{
    if (data.empty()) return x;
    auto& slot = data[(size_t) index];
    auto delayed = slot;
    slot = x;
    if (++index == (int) data.size()) index = 0;
    return delayed;
}

// Read before pushing the current sample, so both taps share one timeline.
inline float readEarlier (const std::vector<float>& data, int index, int advance)
{
    jassert (advance >= 0 && advance < (int) data.size());
    const int tap = index + advance;
    return data[(size_t) (tap < (int) data.size() ? tap : tap - (int) data.size())];
}

template <size_t N>
Coefficients lookup (const std::array<Coefficients, N>& table, float index)
{
    auto left = std::clamp ((int) index, 0, (int) N - 2);
    float fraction = std::clamp (index - (float) left, 0.f, 1.f);
    Coefficients result;
    for (size_t i = 0; i < result.size(); ++i)
    {
        const double start = table[(size_t) left][i];
        result[i] = start + fraction * (table[(size_t) left + 1][i] - start);
    }
    return result;
}

Coefficients matchBell (double hz, double sampleRate, double db)
{
    if (std::abs (db) < .001) return { 1, 0, 0, 0, 0 };
    auto result = bell (hz, sampleRate, db, 1.3);
    for (auto& c : result) c = (float) c;
    return result;
}

// Unit peak, continuous slope at either rail, zero bias.
inline float softClip (float x)
{
    const float u = std::clamp (x, -2.f, 2.f);
    return u * (1 - .25f * std::abs (u));
}

#if JUCE_MAC
// Keep the zero-latency head small. Long cabinet tails use a larger FFT
// only once per 512 samples, independent of the host block size.
constexpr int cabinetBlock = 64;
constexpr int cabinetHead = 512;
#else
// Windows x64 has a specialised 512-point inverse FFT. A smaller head
// would route both transforms through the generic JUCE fallback.
constexpr int cabinetBlock = chunkSize;
constexpr int cabinetHead = 0;
#endif

void convolve (Convolver& effect, Samples& audio, int count, int channels, int maxBlock)
{
    auto block = juce::dsp::AudioBlock<float> (audio).getSubsetChannelBlock (0, (size_t) channels)
                                                   .getSubBlock (0, (size_t) count);
    for (int start = 0; start < count; start += maxBlock)
    {
        auto part = block.getSubBlock ((size_t) start, (size_t) std::min (count - start, maxBlock));
        juce::dsp::ProcessContextReplacing<float> context (part);
        effect.process (context);
    }
}

void peakHold (std::atomic<float>& level, float peak)
{
    if (peak > level.load (std::memory_order_relaxed))
        level.store (peak, std::memory_order_relaxed);
}
}

MatchFilters matchFilters (const ToneCurve& curve, double rate, float depth, float smoothing)
{
    MatchFilters filters;
    for (size_t k = 0; k < curve.size(); ++k)
    {
        const float a = curve[k == 0 ? 0 : k - 1];
        const float b = curve[std::min (curve.size() - 1, k + 1)];
        const float gain = mix (curve[k], .5f * (a + b), .5f * smoothing) * depth;
        filters[k] = matchBell (bandHz[k], rate, gain);
    }
    return filters;
}

Coefficients Calibration::cutFilter (int id, float position, double sampleRate) const
{
    const bool off = id == loCut ? position <= .000001f : position >= .999999f;
    if (off) return { 1, 0, 0, 0, 0 };
    const auto& table = id == pitchCut ? octave : cuts[(size_t) (id - loCut)];
    return rate == sampleRate ? lookup (table, position * 100.f)
                              : butterworth (physical (id, position), sampleRate, id == loCut);
}

std::shared_ptr<const Calibration> Calibration::shared (double sampleRate)
{
    // Only prepare() acquires a bank. Never copy a shared_ptr in render().
    // Distinct host rates may select the same embedded capture. Resampling
    // and every mutable delay line still belong to the individual instance.
    struct Slot
    {
        std::mutex mutex;
        std::weak_ptr<const Calibration> bank;
    };
    static std::array<Slot, rates.size()> slots;
    auto& slot = slots[calibrationIndex (sampleRate)];
    const std::lock_guard<std::mutex> guard (slot.mutex);
    if (auto existing = slot.bank.lock()) return existing;
    auto next = std::make_shared<Calibration>();
    next->read (sampleRate);
    slot.bank = next;
    return next;
}

void Calibration::read (double sr, bool includeImpulses)
{
    rate = rates[calibrationIndex (sr)];
    juce::MemoryInputStream data (BinaryData::Profiles_bin, BinaryData::Profiles_binSize, false);
    for (auto r : rates)
    {
        for (auto& value : driveGain) value = data.readFloat();
        inputSaturation = data.readFloat();
        for (auto& band : dynamics)
            band = { data.readFloat(), data.readFloat(), data.readFloat(), data.readFloat() };
        // Preserve the bank format, skipping the four legacy EQ tables.
        data.skipNextBytes (4 * 25 * 5 * sizeof (float));
        for (auto& band : cuts)
            for (auto& row : band)
                for (auto& value : row) value = data.readFloat();
        for (auto& row : octave)
            for (auto& value : row) value = data.readFloat();
        for (auto& filter : filters)
        {
            const int length = (int) data.readFloat();
            if (r == rate && includeImpulses)
            {
                filter.setSize (1, length);
                auto* p = filter.getWritePointer (0);
                for (int k = 0; k < length; ++k) p[k] = data.readFloat();
            }
            else
                data.skipNextBytes ((juce::int64) length * 4);
        }
        if (r == rate) break;
    }

    // Between the two knees the gain is constant. Leave a narrow guard
    // on each boundary for the normal dB calculation and its rounding.
    for (auto& band : dynamics)
    {
        band.lowerPower = std::pow (10.f, .1f * (band.lowerThreshold + .001f));
        band.upperPower = std::pow (10.f, .1f * (band.upperThreshold - .001f));
        band.flatGain = dbGain (std::min (0.f, band.trim));
    }

    // The high-rate cab captures have proportionally more IR samples.
    // Match their gain and the separately measured post-dynamics level to
    // the 48 kHz bank, without changing drive or the detector thresholds.
    ampOutputGain = 1.f;
    if (includeImpulses && (rate == 88200 || rate == 96000))
    {
        filters[cab].applyGain ((float) (48000.0 / rate));
        ampOutputGain = dbGain (rate == 88200 ? -3.55f : -4.16f);
    }
}

float Calibration::Dynamics::gain (float meanSquare) const
{
    if (meanSquare >= lowerPower && meanSquare <= upperPower) return flatGain;
    const float level = 10.f * std::log10 (std::max (1.e-20f, meanSquare));
    const float below = std::max (0.f, lowerThreshold - level);
    const float above = std::max (0.f, level - upperThreshold);
    const float db = trim + .18377223f * below - slope * above;
    return dbGain (std::min (0.f, db));
}

// Symmetric, four-phase windowed sinc. The group delay of each pass is
// "radius" base-rate samples. Keep the I/O latency budget in prepare() aligned.
void OversampledClip::prepare()
{
    // Blackman on the way up, Kaiser on the way down. The latter keeps
    // more of the upper harmonics after the gain stage at 44.1/48 kHz.
    constexpr int midpoint = radius * 4;
    constexpr int length = 2 * midpoint + 1;
    std::array<double, length> up {}, down {};
    using Window = juce::dsp::WindowingFunction<double>;
    Window::fillWindowingTables (down.data(), down.size(), Window::kaiser, false, 5.0);
    for (int k = 0; k < length; ++k)
    {
        const double u = (k - midpoint) * pi;
        const double sinc = k == midpoint ? 1.0 : 4 * std::sin (.25 * u) / u;
        up[(size_t) k] = sinc * (.42 + .5 * std::cos (u / midpoint) + .08 * std::cos (2 * u / midpoint));
        down[(size_t) k] *= sinc;
    }
    const double sum = std::accumulate (down.begin(), down.end(), 0.);
    // Store the four phases side by side. The first phase is a pure
    // integer delay on the way up and a single centre tap on the way down.
    interpolate[radius][0] = 1.f;
    decimate[radius][0] = (float) (down[midpoint] / sum);
    for (size_t i = 0; i < taps; ++i)
        for (size_t phase = 1; phase < 4; ++phase)
        {
            if (4 * i + phase < length)
                interpolate[i][phase] = (float) up[4 * i + phase];
            if (4 * i >= phase)
                decimate[i][phase] = (float) (down[4 * i - phase] / sum);
        }
    reset();
}

void OversampledClip::reset()
{
    input.fill (0.f);
    clipped.fill ({});
    cursor = 0;
}

float OversampledClip::tick (float x, float gain)
{
    if (--cursor < 0) cursor = taps - 1;
    auto* dry = input.data() + cursor;
    auto* wet = clipped.data() + cursor;
    dry[0] = dry[taps] = x;

    // Keep exactly the pairwise reduction order used during calibration.
    static_assert (taps == 9);
    const auto dot = [] (auto term)
    {
        const auto a = term (0) + term (4);
        const auto b = term (1) + term (5);
        const auto c = term (2) + term (6);
        const auto d = term (3) + term (7);
        return (a + b) + (c + d) + term (8);
    };
   #if JUCE_USE_SIMD
    using Vec = juce::dsp::SIMDRegister<float>;
    if constexpr (Vec::size() == 4)
    {
        auto load = [] (const Phases& phases) { return Vec::fromRawArray (phases.data()); };
        const auto up = dot ([&] (size_t i) { return load (interpolate[i]) * dry[i]; });
        const auto u = Vec::max (-2.f, Vec::min (2.f, up * gain));
        (u * (Vec (1.f) - Vec::abs (u) * .25f)).copyToRawArray (wet[0].data());
        wet[taps] = wet[0];
        const auto down = dot ([&] (size_t i) { return load (decimate[i]) * load (wet[i]); });
        return down[0] + down[1] + down[2] + down[3];
    }
   #endif
    float result = 0;
    for (size_t phase = 0; phase < 4; ++phase)
    {
        const float up = dot ([&] (size_t i) { return interpolate[i][phase] * dry[i]; });
        wet[0][phase] = wet[taps][phase] = softClip (gain * up);
        result += dot ([&] (size_t i) { return decimate[i][phase] * wet[i][phase]; });
    }
    return result;
}

// Capture runs in the same sample clock as the input and output meters.

void InputAdjustment::measure (const Samples& io, double rate, bool sumToMono)
{
    State requested = start;
    if (state.compare_exchange_strong (requested, listening))
    {
        remaining = juce::roundToInt (rate * 3);
        peak = 0;
        reachedLimit = false;
    }
    else if (requested != listening)
        return;

    int n = std::min (remaining, io.getNumSamples());
    const float rawPeak = n > 0 ? io.getMagnitude (0, n) : 0;
    reachedLimit = reachedLimit || rawPeak >= .9999f;
    if (sumToMono)
    {
        for (int i = 0; i < n; ++i)
            peak = std::max (peak, std::abs (io.getSample (0, i) + io.getSample (1, i)));
    }
    else
        peak = std::max (peak, rawPeak);
    remaining -= n;
    remainingTenths.store ((int) std::ceil (10 * remaining / rate));
    if (remaining == 0)
    {
        constexpr float targetDb = -12.f;
        adjustedDb.store (std::clamp (targetDb - gainDb (peak), -30.f, 30.f));
        State expected = listening;
        State result = reachedLimit ? atLimit : ready;
        if (peak < .00316228f || ! std::isfinite (peak)) result = tooQuiet;
        state.compare_exchange_strong (expected, result);
    }
}

void ToneCapture::begin()
{
    const juce::SpinLock::ScopedLockType guard (lock);
    tooQuiet.store (false);
    progress.store (.00001f);
    if (++sequence == 0) ++sequence;
    request.store (sequence);
}

void ToneCapture::cancel()
{
    const juce::SpinLock::ScopedLockType guard (lock);
    request.store (0);
    progress.store (0);
    tooQuiet.store (false);
}

void ToneCapture::tryCancel()
{
    if (request.load() == 0) return;
    const juce::SpinLock::ScopedTryLockType guard (lock);
    if (! guard.isLocked()) return;
    request.store (0);
    progress.store (0);
    tooQuiet.store (false);
}

void ToneCapture::setCurve (const ToneCurve& values, bool enabled)
{
    setProfile ({ values, enabled, false });
}

void ToneCapture::setProfile (const Profile& profile)
{
    const juce::SpinLock::ScopedLockType guard (lock);
    request.store (0);
    progress.store (0);
    tooQuiet.store (false);
    current = profile;
    ++revision;
}

ToneCapture::Profile ToneCapture::readProfile() const
{
    const juce::SpinLock::ScopedLockType guard (lock);
    return current;
}

// Audio callbacks never wait for a preset or state transaction. If the
// profile is busy, retry next block with the previous complete curve.
void ToneCapture::tryRead (Profile& destination, unsigned& seen) const
{
    const juce::SpinLock::ScopedTryLockType guard (lock);
    if (! guard.isLocked()) return;
    destination = current;
    seen = revision.load();
}

void ToneCapture::tryReport (unsigned job, float completed, const ToneCurve& energy)
{
    const juce::SpinLock::ScopedTryLockType guard (lock);
    if (! guard.isLocked() || request.load() != job) return;
    if (completed < 1.f)
    {
        progress.store (completed);
        return;
    }
    request.store (0);
    progress.store (0);
    const float total = std::accumulate (energy.begin(), energy.end(), 0.f);
    if (total > 1.e-5f && std::isfinite (total))
    {
        current.curve = current.hasTarget ? ReferenceMeter::correction (current.target, energy)
                                          : correction (energy);
        current.enabled = current.learned = true;
        ++revision;
    }
    else
        tooQuiet.store (true);
}

ToneCurve ToneCapture::correction (const ToneCurve& power)
{
    // Match a broad guitar DI tilt while leaving overall level to the input trim.
    ToneCurve out;
    float mean = 0;
    for (size_t k = 0; k < power.size(); ++k)
    {
        float tilt = -4.5f * std::log2 (bandHz[k] / 170.f);
        out[k] = tilt - 10.f * std::log10 (std::max (power[k], 1.e-15f));
        mean += out[k];
    }
    for (float& v : out) v = std::clamp (v - mean / profileBands, -12.f, 12.f);
    return out;
}

void Engine::analyse (float x)
{
    if (captureLeft > 0)
    {
        capturePeak = std::max (capturePeak, std::abs (x));
        spectrum[(size_t) fftIndex++] = x;
        if (fftIndex == captureSize)
        {
            juce::FloatVectorOperations::multiply (spectrum.data(), captureWindow.data(), captureSize);
            analyser.performFrequencyOnlyForwardTransform (spectrum.data(), true);
            for (size_t k = 0; k < energies.size(); ++k)
            {
                const auto centre = static_cast<double> (bandHz[k]) * captureSize / rate;
                int left = std::clamp ((int) (centre * .77), 1, captureSize / 2 - 1);
                int end = std::clamp ((int) (centre * 1.30), left + 1, captureSize / 2);
                float sum = 0;
                for (int i = left; i < end; ++i)
                    sum += spectrum[(size_t) i] * spectrum[(size_t) i];
                energies[k] += sum / (end - left);
            }
            fftIndex = 0;
        }
        if (--captureLeft == 0 && capturePeak < .001f) energies.fill (0);
    }
    if (meters.tuner.load (std::memory_order_relaxed))
    {
        tuneLP += (x - tuneLP) * (float) (1 / (1 + rate / 4700));
        if (++divider >= decimate)
        {
            divider = 0;
            tuneBuffer[(size_t) tuneIndex++] = tuneLP;
            if (tuneIndex > 1536 && tuneIndex % 32 == 0) updateTuner();
        }
    }
}

void Engine::updateTuner()
{
    // 256 samples of the next 768-sample correlation window are already
    // available at the start of each 512-sample hop. Process 48 samples
    // for every 32 received, publishing on the same sample as before.
    const int end = (tuneIndex - 1536) * 3 / 2;
    const int start = end - 48;
    const double fs = rate / decimate;
    const int first = std::max (2, (int) (fs / 1300));
    const int last = std::min (700, (int) (fs / 26));
    const auto* a = tuneBuffer.data() + 1280;
    if (start == 0)
    {
        tuneCross.fill (0.f);
        tuneEnergy.fill (.0001f);
    }
   #if JUCE_INTEL && JUCE_64BIT
    // Groups of 16 may extend to lag 703. Keep lags in reverse order
    // within each vector until the last slice, avoiding per-sample shuffles.
    for (int lag = 0; lag <= last + 1; lag += 16)
    {
        __m128 cross[4], energy[4];
        for (int group = 0; group < 4; ++group)
        {
            cross[group] = _mm_loadu_ps (tuneCross.data() + lag + 4 * group);
            energy[group] = _mm_loadu_ps (tuneEnergy.data() + lag + 4 * group);
        }
        for (int i = start; i < end; i += 2)
        {
            const auto u = _mm_set1_ps (a[i]);
            const auto uu = _mm_mul_ps (u, u);
            for (int group = 0; group < 4; ++group)
            {
                const auto v = _mm_loadu_ps (a + i - lag - 3 - 4 * group);
                cross[group] = _mm_add_ps (cross[group], _mm_mul_ps (u, v));
                energy[group] = _mm_add_ps (energy[group], _mm_add_ps (uu, _mm_mul_ps (v, v)));
            }
        }
        for (int group = 0; group < 4; ++group)
        {
            auto* dst = tuneCross.data() + lag + 4 * group;
            if (end == 768)
            {
                const auto values = _mm_div_ps (_mm_add_ps (cross[group], cross[group]), energy[group]);
                _mm_storeu_ps (dst, _mm_shuffle_ps (values, values, _MM_SHUFFLE (0, 1, 2, 3)));
            }
            else
            {
                _mm_storeu_ps (dst, cross[group]);
                _mm_storeu_ps (tuneEnergy.data() + lag + 4 * group, energy[group]);
            }
        }
    }
   #else
    for (int lag = first - 1; lag <= last + 1; ++lag)
    {
        auto& ab = tuneCross[(size_t) lag];
        auto& energy = tuneEnergy[(size_t) lag];
        for (int i = start; i < end; i += 2)
        {
            const float u = a[i], v = a[i - lag];
            ab += u * v;
            energy += u * u + v * v;
        }
        if (end == 768) ab = 2 * ab / energy;
    }
   #endif
    if (end != 768) return;
    const auto& score = tuneCross;
    float best = 0;
    int peak = 0;
    for (int lag = first; lag <= last; ++lag)
    {
        float v = score[(size_t) lag];
        if (v > best + .025f && v > score[(size_t) lag - 1] && v >= score[(size_t) lag + 1])
        {
            best = v;
            peak = lag;
        }
    }
    float hz = 0;
    if (peak > 0 && best > .65f)
    {
        auto* s = score.data() + peak;
        float curvature = 2 * s[0] - s[1] - s[-1];
        float offset = .5f * (s[1] - s[-1]) / std::max (1.e-8f, curvature);
        hz = (float) fs / (peak + offset);
    }
    meters.tuningHz.store (hz);
    std::memmove (tuneBuffer.data(), tuneBuffer.data() + 512, 1536 * sizeof (float));
    tuneIndex = 1536;
}

Coefficients matchedHighPass (double hz, double sampleRate)
{
    double w = 2 * pi * std::min (hz / sampleRate, .49);
    double r = std::exp (-w / std::sqrt (2.0));
    double a1 = -2 * r * std::cos (w / std::sqrt (2.0)), a2 = r * r;
    double re = 1 + a1 * std::cos (w) + a2 * std::cos (2 * w);
    double im = a1 * std::sin (w) + a2 * std::sin (2 * w);
    double scale = std::hypot (re, im) / (std::sqrt (2.0) * 2 * (1 - std::cos (w)));
    return { scale, -2 * scale, scale, a1, a2 };
}

void PickDetector::prepare (double sampleRate)
{
    interval = std::max (1, juce::roundToInt (sampleRate * .01));
    hold = std::max (1, juce::roundToInt (sampleRate * .0075));
    history.resize ((size_t) interval * 2);
    maxima.resize ((size_t) hold + 1);
    firstHP.c = secondHP.c = matchedHighPass (1000, sampleRate);
    reset();
}

void PickDetector::reset()
{
    firstHP.reset();
    secondHP.reset();
    std::fill (history.begin(), history.end(), 0.0);
    recent = prior = reduction = 0;
    cursor = head = tail = 0;
    now = 0;
}

void PickDetector::setAmount (float v, double sampleRate)
{
    release = std::exp (-1 / (.01 * sampleRate * (1 + v * v * v)));
    intensity = v * 90 * std::log (10.) / 20;
    lastPeak = -1;
}

float PickDetector::tick (float sample)
{
    // Compare rectified high-frequency energy in adjacent 10 ms windows.
    const auto value = std::abs (secondHP.run (firstHP.run (sample)));
    const int midIndex = cursor < interval ? cursor + interval : cursor - interval;
    const auto middle = history[(size_t) midIndex];
    prior += middle - history[(size_t) cursor];
    recent += value - middle;
    history[(size_t) cursor] = value;
    if (++cursor == (int) history.size()) cursor = 0;
    const auto floor = std::max (interval * 1.e-5, prior);
    double depth = 0;
    if (recent > 1.99526231497 * floor)
    {
        const double t = std::max (0., (30 - 20 * std::log10 (recent / floor)) / 24);
        depth = 1 - t * t;
    }

    // Monotone peak queue. Its capacity cannot exceed the lookback in samples.
    if (head != tail && maxima[(size_t) head].expires <= now)
        head = head < hold ? head + 1 : 0;
    while (head != tail)
    {
        int prev = tail == 0 ? hold : tail - 1;
        if (maxima[(size_t) prev].value > depth) break;
        tail = prev;
    }
    maxima[(size_t) tail] = { depth, now++ + hold };
    tail = tail < hold ? tail + 1 : 0;
    const double peak = maxima[(size_t) head].value;
    if (peak != lastPeak)
    {
        lastPeak = peak;
        heldTarget = peak > 0 ? std::expm1 (intensity * peak) : 0;
    }
    reduction = heldTarget + release * std::max (0., reduction - heldTarget);
    return (float) (1 / (1 + reduction));
}

void VoiceGate::prepare (double rate)
{
    attack = (float) (1 - std::exp (-1 / (rate * .005)));
    mainRelease = (float) (1 - std::exp (-1 / (rate * .020)));
    octaveRelease = attack;
    const double k = std::tan (pi * std::min (.45, 1000 / rate));
    feed = 1 / (1 + k);
    feedback = (k - 1) * feed;
    reset();
}

void VoiceGate::reset()
{
    detector = 0;
    direct = lower = {};
}

void VoiceGate::configure (float gateThreshold)
{
    thresholdDb = gateThreshold;
    threshold = gateThreshold <= -100.f ? 0.f : dbGain (gateThreshold);
}

void Shaper::prepare (double sampleRate)
{
    rate = sampleRate;
    pick.prepare (sampleRate);
    reset();
}

void Shaper::reset()
{
    lowpass.reset();
    highpass.reset();
    pick.reset();
}

void Shaper::configure (float chugAmount, float freq)
{
    if (amount > 0 && chugAmount == 0)
    {
        lowpass.reset();
        highpass.reset();
    }
    amount = chugAmount;
    const double w = 2 * pi * freq / rate;
    const double pole = std::exp (-w);
    const double a = .81831 + .035 * w * w;
    const double t = 1 - pole;
    const double u = a * t, v = (1 - a) * t;
    const double hp = (t / w) * (t / w);
    lowpass.c  = { u * u, 2 * u * v, v * v, -2 * pole, pole * pole };
    highpass.c = { hp, -2 * hp, hp, -2 * pole, pole * pole };
    pick.setAmount (amount, rate);
}

float VoiceGate::highPass (float input, double& state) const
{
    const double scaled = feed * input;
    const double y = scaled + state;
    state = -scaled - feedback * y;
    return (float) y;
}

float VoiceGate::gateGain (float sample, float& envelope, float release) const
{
    const float diff = std::abs (sample) - envelope;
    envelope += diff * (diff > 0 ? attack : release);
    if (envelope >= threshold) return 1;
    // Stay just below 1% amplitude so samples at the 40 dB boundary
    // still use the calibrated curve.
    if (envelope < threshold * .0099f) return 0;
    const float delta = thresholdDb - gainDb (envelope);
    if (delta > 40) return 0;
    const float reduction = delta < 20 ? .05f * delta * delta : 20 + 6 * (delta - 20);
    return dbGain (-reduction);
}

void VoiceGate::process (float input, float& main, float& octave)
{
    // Both gates listen to the same dry signal. Only the signal filter
    // and the two release envelopes carry independent voice history.
    const float key = highPass (input, detector);
    const auto apply = [&] (Path& path, float sample, float release)
    {
        const float treble = highPass (sample, path.highPassState);
        const float fullGain = gateGain (input, path.full, release);
        const float trebleGain = gateGain (key, path.treble, release);
        return sample * fullGain + treble * (trebleGain - fullGain);
    };
    main = apply (direct, main, mainRelease);
    octave = apply (lower, octave, octaveRelease);
}

float Shaper::tick (float x)
{
    const float pickGain = pick.tick (x);
    if (amount <= 0) return x;
    return lowpass.tick (x) * pickGain - highpass.tick (x);
}

void Calibration::load (Convolver& instance, int index) const
{
    instance.loadImpulseResponse (Samples (filters[(size_t) index]), rate,
                                  Convolver::Stereo::no, Convolver::Trim::no, Convolver::Normalise::no);
}

void Amplifier::prepare (const Calibration& bank, const juce::dsp::ProcessSpec& spec, const Amplifier* sameModel)
{
    // All three detectors have the same IR. The parallel amp also uses the
    // same crossover and preamp, but every path needs its own delay lines.
    if (sameModel != nullptr)
    {
        pre.prepareLike (sameModel->pre);
        crossover.prepareLike (sameModel->crossover);
        bands.front().detector.prepareLike (sameModel->bands.front().detector);
    }
    else
    {
        pre.prepare (bank.rate, spec, { &bank.filters[Calibration::pre] });
        crossover.prepare (bank.rate, spec, { &bank.filters[Calibration::postLow], &bank.filters[Calibration::postMid],
                                             &bank.filters[Calibration::postHigh] });
        bands.front().detector.prepare (bank.rate, spec, { &bank.filters[Calibration::sidechain] });
    }
    for (size_t i = 1; i < bands.size(); ++i)
        bands[i].detector.prepareLike (bands.front().detector);
    for (auto& band : bands)
        band.audio.setSize ((int) spec.numChannels, (int) spec.maximumBlockSize);
    for (auto& clip : clippers) clip.prepare();
    key.setSize ((int) spec.numChannels, (int) spec.maximumBlockSize);
    powerSmoothing = (float) (1 - std::exp (-1 / (spec.sampleRate * .010)));
}

void Amplifier::reset()
{
    pre.reset();
    crossover.reset();
    separateChannels = false;
    toneChannels = {};
    for (auto& clip : clippers) clip.reset();
    for (auto& band : bands)
    {
        band.detector.reset();
        band.meanSquare = 0;
    }
}

void Amplifier::process (Samples& buffer, int count, const Calibration& bank, const float* gain, int inputChannels,
                         const AmpTone& tone, AmpTone::Block frames)
{
    // A stereo insert fed from one DI has identical amp histories until
    // the first differing block. Split before either channel advances.
    if (inputChannels == 2 && ! separateChannels
        && std::memcmp (buffer.getReadPointer (0), buffer.getReadPointer (1), sizeof (float) * (size_t) count) != 0)
    {
        pre.splitStereo();
        crossover.splitStereo();
        for (auto& band : bands) band.detector.splitStereo();
        clippers[1] = clippers[0];
        toneChannels[1] = toneChannels[0];
        separateChannels = true;
    }
    const bool paired = inputChannels == 2 && ! separateChannels;
    const int channels = paired ? 1 : inputChannels;
    const float scale = bank.inputSaturation;
    for (int ch = 0; ch < channels; ++ch)
    {
        auto* x = buffer.getWritePointer (ch);
        for (int i = 0; i < count; ++i)
            x[i] = softClip (x[i] * scale) / scale;
    }
    pre.process (buffer, count, channels, { &buffer }, paired);
    for (int ch = 0; ch < channels; ++ch)
    {
        auto& clip = clippers[(size_t) ch];
        auto& circuit = toneChannels[(size_t) ch];
        auto* x = buffer.getWritePointer (ch);
        if (tone.linkedAtNoon (circuit, frames))
        {
            for (int i = 0; i < count; ++i)
            {
                const float before = x[i];
                x[i] = clip.tick (before, gain[i]);
                tone.trackNoon (circuit, before, x[i]);
            }
            continue;
        }
        for (int i = 0; i < count; ++i)
        {
            const float driven = tone.beforeClip (circuit, frames[i], x[i]);
            x[i] = tone.afterClip (circuit, frames[i], clip.tick (driven, gain[i]));
        }
    }

    // Three phase-aligned outputs. The sidechain filters only the detector,
    // keeping the reconstruction phase and the stereo image intact.
    crossover.process (buffer, count, channels, { &bands[0].audio, &bands[1].audio, &bands[2].audio }, paired);
    // The crossover consumed this amp's input. Reuse it for the linked
    // three-band sum, keeping the parallel octave's history independent.
    for (int ch = 0; ch < channels; ++ch) buffer.clear (ch, 0, count);
    auto* sumLeft = buffer.getWritePointer (0);
    auto* sumRight = channels == 2 ? buffer.getWritePointer (1) : nullptr;
    for (size_t b = 0; b < bands.size(); ++b)
    {
        auto& band = bands[b];
        const auto& settings = bank.dynamics[b];
        band.detector.process (band.audio, count, channels, { &key }, paired);
        const auto* bandLeft = band.audio.getReadPointer (0);
        const auto* bandRight = channels == 2 ? band.audio.getReadPointer (1) : nullptr;
        const auto* left = key.getReadPointer (0);
        // Linked stereo detection still counts both copies of the DI.
        const auto* right = inputChannels == 2 ? key.getReadPointer (channels - 1) : nullptr;
        for (int i = 0; i < count; ++i)
        {
            // Link power across channels. Opposite phase must not cancel the
            // detector, and a one-channel track must only be counted once.
            float power = left[i] * left[i];
            if (right != nullptr) power += right[i] * right[i];
            band.meanSquare += powerSmoothing * (power - band.meanSquare);
            // Keep the detector running through silence, but skip conversion
            // to decibels when there is no band signal to scale.
            if (bandLeft[i] == 0.f && (bandRight == nullptr || bandRight[i] == 0.f)) continue;
            const float multiplier = settings.gain (band.meanSquare);
            sumLeft[i] += bandLeft[i] * multiplier;
            if (sumRight != nullptr) sumRight[i] += bandRight[i] * multiplier;
        }
    }
    for (int ch = 0; ch < channels; ++ch)
    {
        auto* x = buffer.getWritePointer (ch);
        if (bank.ampOutputGain != 1.f)
            juce::FloatVectorOperations::multiply (x, bank.ampOutputGain, count);
        for (int i = 0; i < count; ++i)
            x[i] = tone.powerStage (toneChannels[(size_t) ch], frames[i], x[i]);
    }
    if (paired) buffer.copyFrom (1, 0, buffer, 0, 0, count);
}

Engine::Engine()
    : workQueue (512), cabinet (Convolver::NonUniform { cabinetHead }, workQueue), radio (workQueue)
{
    // Build the periodic DI window once, outside the real-time callback.
    for (int i = 0; i < captureSize; ++i)
        captureWindow[(size_t) i] = (float) (.5 - .5 * std::cos (2 * pi * i / captureSize));
}

void Engine::setCab (Samples&& inputIR, double sampleRate)
{
    const juce::SpinLock::ScopedLockType lock (cabLock);
    irRate = queuedRate = sampleRate;
    customIR = std::move (inputIR);
    queuedIR = customIR;
    cabPending.store (true);
}

void Engine::useInternalCab()
{
    const juce::SpinLock::ScopedLockType lock (cabLock);
    // Loading the same IR again crossfades to a convolver with empty history.
    if (irRate == 0) return;
    irRate = queuedRate = 0;
    customIR = {};
    if (! calibration)
    {
        queuedIR = {};
        cabPending.store (false);
        return; // The first prepare() loads the internal cabinet.
    }
    queuedIR = calibration->filters[Calibration::cab];
    cabPending.store (true);
}

void Engine::updateCab()
{
    if (! cabPending.load()) return;
    const juce::SpinLock::ScopedTryLockType lock (cabLock);
    if (! lock.isLocked()) return;
    const bool custom = queuedRate > 0;
    cabinet.loadImpulseResponse (std::move (queuedIR), custom ? queuedRate : calibration->rate,
                                  custom ? Convolver::Stereo::yes : Convolver::Stereo::no,
                                  Convolver::Trim::no,
                                  custom ? Convolver::Normalise::yes : Convolver::Normalise::no);
    cabPending.store (false);
}

void SpectrumFeed::push (const Samples& buffer, int channels)
{
    if (! enabled.load (std::memory_order_relaxed)) return;
    const int count = std::min (buffer.getNumSamples(), fifo.getFreeSpace());
    if (count <= 0) return;
    const int offset = buffer.getNumSamples() - count;
    const auto write = fifo.write (count);
    for (int ch = 0; ch < 2; ++ch)
    {
        const int source = std::min (ch, channels - 1);
        samples.copyFrom (ch, write.startIndex1, buffer, source, offset, write.blockSize1);
        if (write.blockSize2 > 0)
            samples.copyFrom (ch, write.startIndex2, buffer, source, offset + write.blockSize1, write.blockSize2);
    }
}

void CutFilter::reset()
{
    current.reset();
    remaining = 0;
}

void CutFilter::set (const Coefficients& next, int rampSamples)
{
    requested = next;
    if (rampSamples == 0)
    {
        reset();
        current.c = next;
    }
    else if (remaining == 0 && current.c != next)
    {
        length = rampSamples;
        startTransition();
    }
}

void CutFilter::startTransition()
{
    incoming.reset();
    incoming.c = requested;
    remaining = length;
}

float CutFilter::tick (float x)
{
    if (remaining == 0) return current.tick (x);
    const float t = 1.f - (float) --remaining / length;
    const float y = mix (current.tick (x), incoming.tick (x), t * t * (3 - 2 * t));
    if (remaining == 0)
    {
        current = incoming;
        // Coalesce rapid automation without interrupting an ongoing fade.
        if (current.c != requested) startTransition();
    }
    return y;
}

int Engine::prepare (double sr, int channels, bool monitor, Timing mode)
{
    rate = sr > 0 ? sr : 48000;
    outputFeed.sampleRate.store (rate);
    channelCount = std::clamp (channels, 1, 2);
    gainSmoothing = (float) (1 - std::exp (-1 / (rate * .002)));
    toneStack.prepare (rate);
    sheep.prepare (rate, channelCount);
    sheepMix.reset (rate, .022);
    doubler.prepare (rate);
    warm.prepare (rate, channelCount, chunkSize);
    referenceMeter.prepare (rate);
    diMix.reset (rate, .012);
    referenceMix.reset (rate, .012);
    driveScale.reset (rate, .008);
    for (auto* blend : { &ampMix, &cabMix, &loFiMix, &outputMix, &dirtMix })
        blend->reset (rate, .008);
    const auto captured = Calibration::shared (rate);
    const auto& bank = *captured;
    const int ampLatency = juce::roundToInt (3 * rate / bank.rate) + 2 * OversampledClip::radius;
    latencySamples = 11 + std::max (ampLatency, juce::roundToInt (rate * .0075));
    const int lookahead = latencySamples - 11 - ampLatency;
    // Leave 1 ms between the gate key and its signal, including the
    // 11-sample Low Dirt alignment. Shifted notes use the full delay.
    monitoring = monitor;
    const int gateLead = std::max (12, juce::roundToInt (rate * .001));
    liveAdvance = std::max (0, latencySamples - ampLatency - gateLead);
    // A falling head reads progressively older samples. A rising head
    // catches up with the writer and needs a 3 ms splice plus a margin.
    upAdvance = std::max (0, lookahead - juce::roundToInt (rate * .0035));
    transition.reset (rate, .008);
    upperGain.reset (rate, .008);
    octaveGain.reset (rate, .008);
    publishLatency (mode);
    for (auto& v : voices)
    {
        // A DAW can enable monitoring after prepareToPlay. Reserve all
        // pitch histories here so switching never allocates in render().
        v.upward.prepare (rate, latencySamples - ampLatency);
        v.livePitch.prepare (rate, lookahead - upAdvance, lookahead - liveAdvance);
        v.shape.prepare (rate);
        v.lookAhead.resize ((size_t) lookahead);
        v.noiseGate.prepare (rate);
        v.trigger.prepare (rate);
        v.pitch.prepare (rate, latencySamples - ampLatency);
        v.directDelay.resize ((size_t) latencySamples);
        v.ampDelay.resize ((size_t) ampLatency);
    }
    bank.load (radio, Calibration::loFi);
    {
        const juce::SpinLock::ScopedLockType lock (cabLock);
        calibration = captured;
        if (irRate > 0)
            cabinet.loadImpulseResponse (Samples (customIR), irRate, Convolver::Stereo::yes,
                                          Convolver::Trim::no, Convolver::Normalise::yes);
        else
            bank.load (cabinet, Calibration::cab);
        cabPending.store (false);
    }
    juce::dsp::ProcessSpec spec { rate, chunkSize, (juce::uint32) channelCount };
    primary.prepare (bank, spec);
    secondary.prepare (bank, spec, &primary);
    lowDirt.prepare (bank.rate, spec, { &bank.filters[Calibration::lowDirt] });
    cabinet.prepare ({ rate, cabinetBlock, spec.numChannels });
    radio.prepare (spec);
    for (auto* buffer : { &main, &clean, &bass, &delayed, &ampDry, &nylonReturn })
        buffer->setSize (channelCount, chunkSize);
    decimate = std::max (1, juce::roundToInt (rate / 12000));
    reset();
    return monitoringLatency();
}

void Engine::resetWorm()
{
    for (auto& v : voices)
    {
        v.shape.reset();
        v.readIndex = 0;
        std::fill (v.lookAhead.begin(), v.lookAhead.end(), 0.f);
        v.noiseGate.reset();
        v.trigger.reset();
        v.pitch.reset();
        if (monitoring) v.upward.reset();
        v.livePitch.reset();
        v.thickenLP.reset();
        for (auto& stage : v.cuts) stage.reset();
        std::fill (v.ampDelay.begin(), v.ampDelay.end(), 0.f);
        v.dirtDelay.fill (0);
        v.octaveDelay.fill (0);
        v.octaveCursor = 0;
        v.ampCursor = v.dirtCursor = 0;
    }
    activePitch = {};
    primary.reset();
    secondary.reset();
    doubler.reset();
    previouslyParallel = false;
    lowDirt.reset();
    cabinet.reset();
    radio.reset();
}

void Engine::reset()
{
    resetWorm();
    sheep.reset();
    for (auto& voice : voices)
    {
        std::fill (voice.directDelay.begin(), voice.directDelay.end(), 0.f);
        voice.directCursor = 0;
    }
    meters.compressionDb.store (0);
    warmup = 0;
    runWorm = runSheep = false;
    fresh = true;
    tuneLP = 0;
    divider = tuneIndex = fftIndex = captureLeft = 0;
    captureJob = 0;
    referenceJob = 0;
    referenceLeft = 0;
    auto listening = InputAdjustment::listening;
    inputAdjustment.state.compare_exchange_strong (listening, InputAdjustment::start);
    meters.tuningHz.store (0);
    meters.rawInputAtLimit.store (false);
}

void Engine::setFilters (const Settings& v, bool first)
{
    if (first || previous[warmOn] != v[warmOn] || previous[warmDepth] != v[warmDepth]
        || previous[warmA] != v[warmA] || previous[warmB] != v[warmB])
        warm.configure (v, first);
    const auto& bank = *calibration;
    const float target = bank.driveGain[(size_t) physical (drive, v[drive])];
    if (first) driveScale.setCurrentAndTargetValue (target);
    else driveScale.setTargetValue (target);
    setBlend (ampMix, physical (ampOn, v[ampOn]), first);
    setBlend (cabMix, physical (cabOn, v[cabOn]), first);
    setBlend (loFiMix, physical (loFi, v[loFi]), first);
    const bool suppressDirt = v[pitchOn] >= .5f && v[cleanse] >= .5f && physical (whammy, v[whammy]) != 0;
    const float dirtLevel = v[shapeOn] >= .5f && ! suppressDirt ? physical (dirt, v[dirt]) * .01f : 0.f;
    setBlend (dirtMix, dirtLevel, first);
    const auto configureMatch = [&] (ToneCapture& source, ToneCapture::Profile& profile,
                                     unsigned& revision, Blend& blend, auto sections,
                                     int depth, int smoothing, int enabled)
    {
        const auto oldRevision = revision;
        if (revision != source.revision.load()) source.tryRead (profile, revision);
        if (! first && revision == oldRevision && previous[matchOn] == v[matchOn]
            && previous[enabled] == v[enabled] && previous[depth] == v[depth]
            && previous[smoothing] == v[smoothing]) return;
        const bool use = profile.enabled && v[matchOn] >= .5f && v[enabled] >= .5f && v[depth] > 0;
        const bool start = first || ! running (blend);
        setBlend (blend, use ? 1.f : 0.f, first);
        if (! use) return; // Leave the old sections intact during the fade to dry.
        const auto filters = matchFilters (profile.curve, rate, v[depth], v[smoothing]);
        const int ramp = start ? 0 : juce::roundToInt (rate * .012);
        for (auto& voice : voices)
            for (size_t k = 0; k < filters.size(); ++k)
                (voice.*sections)[k].set (filters[k], ramp);
    };
    configureMatch (capture, currentTone, lastCurve, diMix, &Voice::match, amount, smooth, matchOn);
    configureMatch (reference, currentReference, lastReference, referenceMix, &Voice::postMatch,
                    referenceAmount, referenceSmooth, referenceOn);
    const bool initialise = first || ampMix.getCurrentValue() == 0;
    if (initialise || v[low] != previous[low] || v[mid] != previous[mid]
        || v[high] != previous[high] || v[presence] != previous[presence])
        toneStack.set (v[low], v[mid], v[high], v[presence], initialise);
    if (first || v[doubleOn] != previous[doubleOn] || v[spread] != previous[spread])
        doubler.configure (channelCount == 2 && v[doubleOn] >= .5f, physical (spread, v[spread]), first);
    const bool enabled = v[shapeOn] > .5f;
    const bool shapeChanged = first || v[shapeOn] != previous[shapeOn];
    if (shapeChanged || v[chug] != previous[chug] || v[frequency] != previous[frequency])
    {
        const float strength = enabled ? .01f * physical (chug, v[chug]) : 0.f;
        const float hz = physical (frequency, v[frequency]);
        for (auto& voice : voices) voice.shape.configure (strength, hz);
    }
    if (shapeChanged || v[gate] != previous[gate])
    {
        const float gateDb = enabled ? physical (gate, v[gate]) : -100.f;
        for (auto& voice : voices) voice.noiseGate.configure (gateDb);
    }
    const int cutRamp = first ? 0 : juce::roundToInt (rate * .008);
    for (const int id : { pitchCut, loCut, hiCut })
    {
        const float position = v[(size_t) id];
        if (! first && previous[(size_t) id] == position) continue;
        const auto next = bank.cutFilter (id, position, rate);
        for (auto& voice : voices)
        {
            auto& stage = id == pitchCut ? voice.thickenLP : voice.cuts[(size_t) (id - loCut)];
            stage.set (next, cutRamp);
        }
    }
}

// The display must also follow state changes while the transport is stopped.
int Engine::publishLatency (Timing mode)
{
    const int advance = mode == Timing::standard ? 0 : mode == Timing::up ? upAdvance : liveAdvance;
    const int delay = latencySamples - advance;
    if (monitoringLatency() != delay)
        monitorSamples.store (delay, std::memory_order_relaxed);
    return delay;
}

void Engine::render (Samples& io, const Settings& v, bool hostBypass, bool singleDI, Timing mode)
{
    if (latencySamples == 0 || io.getNumChannels() < channelCount) return;
    // Only a physical single input has a guaranteed identical L/R history.
    // Reinitialise dormant channels on a standalone routing change.
    const int voicesNeeded = singleDI ? 1 : channelCount;
    if (! fresh && voicesNeeded != inputVoices) reset();
    inputVoices = voicesNeeded;
    if (inputAdjustment.state.load() != InputAdjustment::idle)
        inputAdjustment.measure (io, rate, channelCount == 2 && v[stereo] < .5f);
    const bool wantSheep = v[voiceMode] >= .5f;
    // A rapid reversal can ask the still-audible standard head to play
    // another interval. Finish its fade before repurposing that head.
    const bool finishFade = ! fresh && mode == Timing::standard && timing != mode
                         && transition.isSmoothing() && current.standard() > 0.f
                         && activePitch.started && activePitch.standardRatio != requestedPitchRatio (v);
    if (! finishFade) selectTiming (mode);
    // Keep the shared history warm across fallback and the return fade.
    if (! monitoring && mode != Timing::standard)
    {
        // Before first opt-in the standard head holds the preview history
        // of a rising note. Keep that head playing throughout the fade.
        if (activePitch.standardRatio > 1)
        {
            static_assert (std::is_nothrow_swappable_v<PitchShifter>);
            for (auto& voice : voices)
                std::swap (voice.pitch, voice.upward);
        }
        monitoring = true;
    }
    const int targetDelay = publishLatency (mode);
    if (wantSheep)
    {
        capture.tryCancel();
        reference.tryCancel();
    }
    const auto requested = wantSheep ? 0u : capture.request.load();
    if (requested != captureJob)
    {
        captureJob = requested;
        capturePeak = 0;
        energies.fill (0);
        fftIndex = 0;
        captureLeft = requested != 0 ? juce::roundToInt (5 * rate) : 0;
    }
    const auto referenceRequest = wantSheep ? 0u : reference.request.load();
    if (referenceRequest != referenceJob)
    {
        referenceJob = referenceRequest;
        referenceLeft = referenceJob == 0 ? 0 : juce::roundToInt (rate * 5);
        referenceMeter.reset();
    }
    const bool off = hostBypass || v[bypass] > .5f || v[power] < .5f;
    setBlend (outputMix, off ? 0.f : 1.f, fresh);
    if (fresh || v[input] != previous[input]) inputTarget = dbGain (physical (input, v[input]));
    if (fresh || v[output] != previous[output]) outputTarget = dbGain (physical (output, v[output]));
    if (fresh)
    {
        inGain = inputTarget;
        outGain = outputTarget;
        sheepMix.setCurrentAndTargetValue (wantSheep ? 1.f : 0.f);
    }

    // Prime the WORM lookahead before fading away from the nylon return.
    const bool startWorm = ! wantSheep && ! runWorm;
    if (startWorm && ! fresh)
    {
        resetWorm();
        warmup = transition.isSmoothing() ? latencySamples : targetDelay;
    }
    if (wantSheep) warmup = 0;
    if (warmup == 0) sheepMix.setTargetValue (wantSheep ? 1.f : 0.f);
    if (wantSheep && ! runSheep && ! fresh) sheep.reset();
    runSheep = wantSheep || running (sheepMix);
    runWorm = ! wantSheep || sheepMix.isSmoothing() || sheepMix.getCurrentValue() < 1.f;
    if (runWorm)
    {
        updateCab();
        if (startWorm || v != previous || lastCurve != capture.revision.load()
            || lastReference != reference.revision.load())
            setFilters (v, startWorm);
    }
    if (runSheep) sheep.configure (v);
    fresh = false;
    previous = v;
    for (int i = 0; i < io.getNumSamples(); i += chunkSize)
    {
        if (finishFade && ! transition.isSmoothing()) selectTiming (mode);
        processChunk (io, i, std::min (chunkSize, io.getNumSamples() - i), v);
    }
    meters.compressionDb.store (runSheep && ! off ? sheep.reductionDb() : 0.f, std::memory_order_relaxed);
    outputFeed.push (io, channelCount);
    if (captureJob != 0)
        capture.tryReport (captureJob, 1.f - (float) (captureLeft / (rate * 5)), energies);
    if (referenceJob != 0)
    {
        const float progress = 1.f - (float) (referenceLeft / (rate * 5));
        reference.tryReport (referenceJob, progress, referenceLeft == 0 ? referenceMeter.levels() : ToneCurve {});
    }
}

void Engine::processCabinetStage (Convolver& effect, Blend& blend, int count)
{
    if (! running (blend)) return;
    const int maxBlock = &effect == &cabinet ? cabinetBlock : chunkSize;
    if (! blend.isSmoothing())
    {
        convolve (effect, main, count, channelCount, maxBlock);
        return;
    }
    // The octave buffer is free once both amp returns have been mixed.
    for (int ch = 0; ch < channelCount; ++ch)
        clean.copyFrom (ch, 0, main, ch, 0, count);
    convolve (effect, main, count, channelCount, maxBlock);
    blendBlock (main, clean, blend, count, channelCount);
    if (! running (blend)) effect.reset();
}

void Engine::selectTiming (Timing mode)
{
    if (! fresh && mode == timing) return;
    timing = mode;
    // Interpolate from the actual mix, including a partially completed fade.
    // The four weights sum to unity even under rapid parameter changes.
    from = current;
    target = { float (mode == Timing::direct), float (mode == Timing::down), float (mode == Timing::up) };
    transition.setCurrentAndTargetValue (fresh ? 1.f : 0.f);
    transition.setTargetValue (1.f);
}

Engine::Mix Engine::nextMix()
{
    const float w = transition.getNextValue();
    if (w >= 1.f) return current = target;
    return current = { mix (from.direct, target.direct, w), mix (from.down, target.down, w),
                       mix (from.up, target.up, w) };
}

float Engine::delayInput (Voice& voice, float x, Mix weightsNow)
{
    auto& data = voice.directDelay;
    auto& cursor = voice.directCursor;
    const float shortWeight = weightsNow.direct + weightsNow.down;
    const float early = shortWeight > 0 ? readEarlier (data, cursor, liveAdvance) : 0.f;
    const float higher = weightsNow.up > 0 ? readEarlier (data, cursor, upAdvance) : 0.f;
    const float full = delaySample (x, data, cursor);
    return weightsNow.standard() * full + shortWeight * early + weightsNow.up * higher;
}

void Engine::processChunk (Samples& io, int offset, int count, const Settings& v)
{
    const bool mono = channelCount == 2 && v[stereo] < .5f;
    const bool analyseInput = captureLeft > 0 || meters.tuner.load (std::memory_order_relaxed);
    // Pull buffer pointers once per chunk. The aligned DI supplies both
    // bypass and SHEEP, even on the first sample after a mode change.
    const auto* inL = io.getReadPointer (0, offset);
    const auto* inR = channelCount == 2 ? io.getReadPointer (1, offset) : inL;
    auto* dryL = delayed.getWritePointer (0);
    auto* dryR = inputVoices == 2 ? delayed.getWritePointer (1) : nullptr;
    auto* cleanL = clean.getWritePointer (0);
    auto* cleanR = inputVoices == 2 ? clean.getWritePointer (1) : nullptr;
    auto* stringsL = runSheep ? nylonReturn.getWritePointer (0) : nullptr;
    auto* stringsR = runSheep && inputVoices == 2 ? nylonReturn.getWritePointer (1) : nullptr;
    bool rawAtLimit = false;
    for (int i = 0; i < count; ++i)
    {
        inGain += (inputTarget - inGain) * gainSmoothing;
        const float left = std::isfinite (inL[i]) ? inL[i] : 0.f;
        const float right = std::isfinite (inR[i]) ? inR[i] : 0.f;
        rawAtLimit |= std::max (std::abs (left), std::abs (right)) >= .9999f;
        if (analyseInput) analyse ((left + right) * .5f * inGain);

        // The dry bypass, SHEEP and both WORM channels follow the same ramp.
        const auto w = weights[(size_t) i] = nextMix();
        const float l = delayInput (voices[0], left, w);
        dryL[i] = l;
        cleanL[i] = (mono ? left + right : left) * inGain;
        float r = l;
        if (inputVoices == 2)
        {
            r = delayInput (voices[1], right, w);
            dryR[i] = r;
            cleanR[i] = mono ? cleanL[i] : right * inGain;
        }
        if (runSheep)
        {
            stringsL[i] = (mono ? l + r : l) * inGain;
            if (stringsR != nullptr) stringsR[i] = mono ? stringsL[i] : r * inGain;
        }
    }
    if (rawAtLimit) meters.rawInputAtLimit.store (true);
    if (inputVoices < channelCount)
        delayed.copyFrom (1, 0, delayed, 0, 0, count);
    if (runWorm)
    {
        processWorm (count, v);
        warm.process (main, count);
    }
    else measureInput (count);
    if (runSheep) sheep.process (nylonReturn, count, inputVoices);

    // Cut transitions are clocked together on both channels. In a steady
    // voice with no post-processing, only the trim and peak meters remain.
    const bool applyCuts = runWorm && (voices[0].cuts[0].isActive() || voices[0].cuts[1].isActive());
    const bool postProcess = applyCuts || referenceLeft > 0 || (runWorm && running (referenceMix));
    // Exponential smoothing can settle a few ULPs from the target. Use
    // the actual settled gain so automation recall remains sample-exact.
    const bool steady = ! outputMix.isSmoothing() && outputMix.getCurrentValue() == 1.f
                     && outGain + (outputTarget - outGain) * gainSmoothing == outGain;
    if (steady && ! postProcess && runWorm != runSheep)
    {
        const auto& source = runWorm ? main : nylonReturn;
        for (int ch = 0; ch < channelCount; ++ch)
        {
            const auto* src = source.getReadPointer (ch);
            auto* dest = io.getWritePointer (ch, offset);
            float peak = 0;
            for (int i = 0; i < count; ++i)
            {
                const float sample = src[i] * outGain;
                dest[i] = std::isfinite (sample) ? sample : 0.f;
                peak = std::max (peak, std::abs (dest[i]));
            }
            peakHold (meters.out[(size_t) ch], peak);
        }
        return;
    }
    for (int i = 0; i < count; ++i)
    {
        outGain += (outputTarget - outGain) * gainSmoothing;
        const float wet = outputMix.getNextValue();
        const bool measuring = referenceLeft > 0 && wet == 1.f;
        const float correction = runWorm ? referenceMix.getNextValue() : 0.f;
        const float sheepLevel = sheepMix.getNextValue();
        if (warmup > 0 && --warmup == 0) sheepMix.setTargetValue (0.f);
        for (int ch = 0; ch < channelCount; ++ch)
        {
            float cut = 0;
            if (runWorm)
            {
                cut = main.getSample (ch, i);
                if (applyCuts)
                {
                    auto& filters = voices[(size_t) ch].cuts;
                    cut = filters[1].tick (filters[0].tick (cut));
                }
                // Capture before reference EQ and output trim, so a second
                // measurement cannot chase the previous correction.
                if (measuring) referenceMeter.addSample (ch, cut);
                if (correction > 0)
                {
                    const float original = cut;
                    for (auto& filter : voices[(size_t) ch].postMatch) cut = (float) filter.tick (cut);
                    if (correction < 1.f) cut = mix (original, cut, correction);
                }
            }
            if (sheepLevel >= 1.f) cut = nylonReturn.getSample (ch, i);
            else if (sheepLevel > 0) cut = mix (cut, nylonReturn.getSample (ch, i), sheepLevel);
            float y = cut * outGain;
            if (wet < 1.f) y = mix (delayed.getSample (ch, i), y, wet);
            io.setSample (ch, offset + i, std::isfinite (y) ? y : 0);
        }
        if (measuring) --referenceLeft;
    }
    for (int ch = 0; ch < channelCount; ++ch)
        peakHold (meters.out[(size_t) ch], io.getMagnitude (ch, offset, count));
}

void Engine::measureInput (int count)
{
    for (int ch = 0; ch < inputVoices; ++ch)
    {
        const auto peak = clean.getMagnitude (ch, 0, count);
        peakHold (meters.in[(size_t) ch], peak);
        if (inputVoices < channelCount) peakHold (meters.in[1], peak);
    }
}

void Engine::processWorm (int count, const Settings& v)
{
    const bool matching = running (diMix);
    const bool amplify = running (ampMix);
    // Keep the outgoing pitch heads running until the short tap fades in.
    if (timing != Timing::direct || weights[0].direct >= 1.f)
    {
        const bool shift = v[pitchOn] >= .5f;
        activePitch.ratio = requestedPitchRatio (v);
        const bool suppressBass = v[cleanse] > .5f && activePitch.ratio != 1;
        activePitch.lower = shift && ! suppressBass ? physical (thicken, v[thicken]) * .01f : 0;
        activePitch.parallel = v[parallel] >= .5f;
    }
    const float pitchRatio = activePitch.ratio;
    const float octaveAmount = activePitch.lower;
    // A preset or automation can change the interval during the fade.
    // Only the incoming live heads should follow the new interval.
    if (timing == Timing::standard) activePitch.standardRatio = pitchRatio;
    if (timing == Timing::up) activePitch.liveUpUnison = pitchRatio == 2.f;
    const float standardRatio = activePitch.standardRatio;
    const bool preview = standardRatio > 1;
    const bool fast = v[latency] >= .5f;
    // THICKEN or CLEANSE may change at the same instant as the
    // direction. Fade the voice levels as well as the read positions.
    const bool immediate = ! activePitch.started || timing == Timing::standard;
    setBlend (upperGain, std::sqrt (1 - octaveAmount), immediate);
    setBlend (octaveGain, std::sqrt (octaveAmount), immediate);
    activePitch.started = true;
    const bool useOctave = running (octaveGain);
    const float octaveRatio = useOctave ? .5f * pitchRatio : 1.f;
    const float standardOctave = useOctave ? .5f * standardRatio : 1.f;
    const bool dirty = running (dirtMix);
    const bool parallelVoice = amplify && activePitch.parallel && useOctave;
    const auto combine = [this] (float upper, float lower, size_t i)
    {
        return upperRamp[i] * upper + octaveRamp[i] * lower;
    };
    for (int i = 0; i < count; ++i)
    {
        const auto index = (size_t) i;
        const auto live = weights[index].direct;
        upperRamp[index] = mix (upperGain.getNextValue(), 1.f, live);
        octaveRamp[index] = octaveGain.getNextValue() * (1.f - live);
        const float diDepth = matching ? diMix.getNextValue() : 0.f;
        for (int ch = 0; ch < inputVoices; ++ch)
        {
            auto& voice = voices[(size_t) ch];
            float x = clean.getSample (ch, i);
            if (diDepth > 0)
            {
                const float directDI = x;
                for (auto& filter : voice.match) x = (float) filter.tick (x);
                if (diDepth < 1.f) x = mix (directDI, x, diDepth);
            }
            clean.setSample (ch, i, x);
            x = voice.shape.tick (x);
            // Reuse the amp bypass scratch space until the pitch stage reads it.
            if (monitoring || preview) ampDry.setSample (ch, i, x);
            if (dirty) bass.setSample (ch, i, x);
            auto& lag = voice.dirtDelay[(size_t) voice.dirtCursor];
            main.setSample (ch, i, lag);
            lag = x;
            if (++voice.dirtCursor == 11) voice.dirtCursor = 0;
        }
    }
    measureInput (count);
    if (dirty)
    {
        lowDirt.process (bass, count, inputVoices, { &bass });
        for (int i = 0; i < count; ++i) dirtRamp[(size_t) i] = dirtMix.getNextValue();
        if (! running (dirtMix)) lowDirt.reset();
    }
    for (int ch = 0; ch < inputVoices; ++ch)
    {
        auto& voice = voices[(size_t) ch];
        auto* x = main.getWritePointer (ch);
        auto* octave = clean.getWritePointer (ch);
        for (int i = 0; i < count; ++i)
        {
            const auto withDirt = [&] (float sample)
            {
                if (! dirty) return sample;
                return mix (sample, std::clamp (bass.getSample (ch, i), -1.f, 1.f), dirtRamp[(size_t) i]);
            };
            const bool onset = voice.trigger.tick (octave[i], pitchRatio != 1 || useOctave);
            const float alignedInput = withDirt (x[i]);
            // Keep both taps on the same shaped timeline even before the
            // first opt-in. Switching must not move a delay across the
            // shaper or feed a falling head the old standard return.
            const float early = monitoring && ! voice.lookAhead.empty()
                              ? readEarlier (voice.lookAhead, voice.readIndex, liveAdvance) : alignedInput;
            float shaped = delaySample (alignedInput, voice.lookAhead, voice.readIndex);
            auto* shifter = &voice.pitch;
            if (monitoring)
            {
                const float ahead = withDirt (ampDry.getSample (ch, i));
                if (preview)
                {
                    voice.pitch.prime (shaped);
                    shifter = &voice.upward;
                    shaped = ahead;
                }
                else voice.upward.prime (ahead);
            }
            else
            {
                voice.livePitch.prime (alignedInput);
                if (preview) shaped = withDirt (ampDry.getSample (ch, i));
            }
            const auto w = weights[(size_t) i];
            const float live = w.direct;
            float pitched = early * live, thick = 0;
            if (const float full = w.standard(); full > 0)
            {
                const auto pair = shifter->tick (shaped, standardRatio, standardOctave, preview, onset, fast);
                pitched += full * pair.first;
                thick = full * pair.second;
            }
            else shifter->prime (shaped);
            if (monitoring)
            {
                const auto pair = voice.livePitch.monitor (alignedInput, pitchRatio, octaveRatio, w.down, w.up, onset, fast);
                pitched += pair.first;
                thick += pair.second;
            }
            // Key the two returns from the DI. The octave closes faster so a
            // delay-line splice cannot smear the space between palm mutes.
            voice.noiseGate.process (octave[i], pitched, thick);
            thick = voice.thickenLP.tick (thick);
            auto& previousOctave = voice.octaveDelay[(size_t) voice.octaveCursor];
            const float aligned = previousOctave;
            previousOctave = thick;
            if (++voice.octaveCursor == (int) voice.octaveDelay.size()) voice.octaveCursor = 0;
            // The +12 octave is already aligned. Fade its seven-sample
            // offset with the corresponding heads on a direction change.
            const float unison = (standardRatio == 2.f ? w.standard() : 0.f)
                               + (activePitch.liveUpUnison ? w.up : 0.f);
            const float serialOctave = unison >= 1.f ? thick : mix (aligned, thick, unison);
            const float sum = combine (pitched, serialOctave, (size_t) i);
            octave[i] = thick;
            ampDry.setSample (ch, i, delaySample (sum, voice.ampDelay, voice.ampCursor));
            x[i] = parallelVoice ? pitched : sum;
        }
    }
    if (previouslyParallel && ! parallelVoice) secondary.reset();
    previouslyParallel = parallelVoice;
    if (amplify)
    {
        // One control trajectory for both channels and both independent amps.
        for (int i = 0; i < count; ++i) driveRamp[(size_t) i] = driveScale.getNextValue();
        const auto frames = toneStack.render (toneFrames.data(), count);
        const auto& bank = *calibration;
        primary.process (main, count, bank, driveRamp.data(), inputVoices, toneStack, frames);
        if (parallelVoice)
        {
            secondary.process (clean, count, bank, driveRamp.data(), inputVoices, toneStack, frames);
            for (int ch = 0; ch < inputVoices; ++ch)
            {
                auto* x = main.getWritePointer (ch);
                for (int i = 0; i < count; ++i)
                    x[i] = combine (x[i], clean.getSample (ch, i), (size_t) i);
            }
        }
        if (ampMix.isSmoothing()) blendBlock (main, ampDry, ampMix, count, inputVoices);
        if (! running (ampMix))
        {
            primary.reset();
            if (previouslyParallel) secondary.reset();
            previouslyParallel = false;
        }
    }
    else
    {
        for (int ch = 0; ch < inputVoices; ++ch)
            main.copyFrom (ch, 0, ampDry, ch, 0, count);
    }
    // Preserve distinct stereo cabinet responses and their independent tails.
    if (inputVoices < channelCount)
        main.copyFrom (1, 0, main, 0, 0, count);
    processCabinetStage (cabinet, cabMix, count);
    processCabinetStage (radio, loFiMix, count);
    if (channelCount == 2)
    {
        auto* left = main.getWritePointer (0);
        auto* right = main.getWritePointer (1);
        auto* dryLeft = delayed.getReadPointer (0);
        auto* dryRight = delayed.getReadPointer (1);
        for (int i = 0; i < count; ++i)
            doubler.process (left[i], right[i], .5f * (dryLeft[i] + dryRight[i]));
    }
}
}
