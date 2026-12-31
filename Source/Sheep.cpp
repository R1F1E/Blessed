#include "Sheep.h"

namespace fjord
{
namespace
{
constexpr double tau = juce::MathConstants<double>::twoPi;

float smoothing (double rate, double ms)
{
    return (float) -std::expm1 (-1000. / (rate * ms));
}

float lowPass (double rate, double hz)
{
    return (float) -std::expm1 (-tau * hz / rate);
}

float interpolate (float a, float b, float t)
{
    if (t <= 0) return a;
    if (t >= 1) return b;
    return a + t * (b - a);
}

float percent (const Settings& values, int index)
{
    return physical (index, values[(size_t) index]) * .01f;
}

void target (juce::SmoothedValue<float>& ramp, float value, double rate, bool first, double seconds = .015)
{
    if (first)
    {
        ramp.reset (rate, seconds);
        ramp.setCurrentAndTargetValue (value);
    }
    else ramp.setTargetValue (value);
}

// Equal-power law for decorrelated returns. Ramp the gains, not the angle.
void wetLevels (juce::SmoothedValue<float>& dry, juce::SmoothedValue<float>& wet, float mix,
                double rate, bool first, double seconds)
{
    const double angle = mix * tau * .25;
    target (dry, mix == 1.f ? 0.f : (float) std::cos (angle), rate, first, seconds);
    target (wet, (float) std::sin (angle), rate, first, seconds);
}

bool active (const juce::SmoothedValue<float>& ramp)
{
    return ramp.isSmoothing() || ramp.getCurrentValue() > 0;
}

template <size_t N>
void load (std::array<ToneSection, N>& stages, const std::array<Coefficients, N>& coefficients, int samples)
{
    for (size_t i = 0; i < stages.size(); ++i)
        stages[i].set (coefficients[i], samples);
}

template <size_t N>
float filter (std::array<ToneSection, N>& stages, double sample)
{
    for (auto& stage : stages) sample = stage.tick (sample);
    return (float) sample;
}

// Second-order resonances and shelves are re-evaluated at the host rate.
// Keep a bounded Q when the upper resonances approach Nyquist.
Coefficients resonator (double hz, double rate, double q, bool highPass)
{
    const double ratio = hz / rate;
    const double w = tau * std::min (.455, ratio);
    if (ratio > .4) q = std::min (q, .707);
    const double c = std::cos (w), alpha = std::sin (w) / (2 * q);
    const double norm = 1 / (1 + alpha);
    const double b = .5 * (highPass ? 1 + c : 1 - c) * norm;
    return { b, (highPass ? -2 : 2) * b, b, -2 * c * norm, (1 - alpha) * norm };
}

Coefficients highShelf (double hz, double rate, double db, double q)
{
    const double w = tau * std::min (.45, hz / rate);
    const double a = std::pow (10., db / 40.);
    const double c = std::cos (w), d = std::sqrt (a) * std::sin (w) / q;
    const double plus = a + 1., minus = a - 1.;
    const double norm = 1. / (plus - minus * c + d);
    return { a * (plus + minus * c + d) * norm, -2. * a * (minus + plus * c) * norm,
             a * (plus + minus * c - d) * norm, 2. * (minus - plus * c) * norm,
             (plus - minus * c - d) * norm };
}

float limitPeak (float value)
{
    const float peak = std::abs (value);
    if (peak < .78f) return value;
    return std::copysign (.78f + .21f * std::tanh ((peak - .78f) / .21f), value);
}
}

void NylonResponse::updateMix (const Settings& v)
{
    amount = percent (v, nylon);
    enabled = v[modelOn] >= .5f;
    const float blend = percent (v, bridge);

    // Parallel send: first bring up the bridge, then fade the top away
    // near the end of the travel. Reserve output headroom for hard picks.
    woodGain = juce::Decibels::decibelsToGain (8.54f) * std::min (1.f, 4.f * (1.f - blend));
    bridgeGain = juce::Decibels::decibelsToGain (13.34f) * std::min (1.f, 1.21f * blend);
}

void NylonResponse::configure (double sampleRate, const Settings& v)
{
    updateMix (v);
    const double size = percent (v, body) - .62;
    const double loss = percent (v, soften) - .64;

    // Approximate the measured contour with a moving air/top resonance,
    // a hollow low mid and two separate pluck and string bands.
    const double sr = sampleRate;
    const double air = std::clamp ((sr - 28000.) / 12000., 0., 1.);
    wood = {{
        resonator (30., sr, .27, true),
        resonator (107. - 10. * size, sr, 1.415 + .52 * size, true),
        bell (151., sr, 6.2 + 6.5 * size, .385),
        bell (351., sr, -2.75 + 3.5 * size, 1.37),
        bell (626., sr, -17., .70),
        bell (1480., sr, 12., .27),
        highShelf (2900., sr, 7.95 - 6. * loss, .805),
        bell (5940., sr, 6.6 - 4. * loss, 1.94),
        bell (13740., sr, 15.6 * air, 1.29),
        resonator (8000., sr, .61, false),
        resonator (11290., sr, .707 + 1.54 * air, false)
    }};
    pickup = {{
        highShelf (358., sr, -10.55, .987),
        bell (1006., sr, -16.2, .55),
        bell (3528., sr, 7.9, .67),
        highShelf (4080., sr, 22.3, 1.18),
        bell (8445., sr, 2.4, 1.4),
        highShelf (14640., sr, -21.1, .735)
    }};
    auto offset = [&v] (int id)
    {
        return physical (id, v[(size_t) id]) - physical (id, controls[(size_t) id].initial);
    };
    tone = {{
        bell (134., sr, 1.3 * offset (sheepLow), .87),
        bell (938., sr, 2.1 * offset (sheepMid), .77),
        highShelf (2480., sr, 1.9 * offset (sheepHigh), .69),
        bell (5850., sr, 1.7 * offset (sheepPresence), .68)
    }};
}

NylonResponse::Transfer NylonResponse::transferAt (std::complex<double> z) const
{
    const auto z2 = z * z;
    auto series = [&] (const auto& filters)
    {
        std::complex<double> total (1., 0.);
        for (const auto& c : filters)
            total *= (c[0] + c[1] * z + c[2] * z2) / (1. + c[3] * z + c[4] * z2);
        return total;
    };
    return { series (wood), series (pickup), series (tone) };
}

double NylonResponse::gain (const Transfer& point) const
{
    const auto acoustic = (double) woodGain * point.wood + (double) bridgeGain * point.pickup;
    return std::abs (point.tone * (1. - amount + (double) amount * acoustic));
}

void Sheep::StringVoice::set (const NylonResponse& curve, int ramp)
{
    load (wood, curve.wood, ramp);
    // The bridge response is fixed for the lifetime of this sample rate.
    if (ramp == 0)
        for (size_t i = 0; i < pickup.size(); ++i)
            pickup[i].c = curve.pickup[i];
    load (tone, curve.tone, ramp);
    neutralTone = std::all_of (tone.begin(), tone.end(), [] (const auto& section) { return section.isIdentity(); });
}

float Sheep::StringVoice::tick (float x, const Sheep& engine, float nylonAmount, float topLevel,
                               float pickupLevel, float softness)
{
    // A fast detector loads the soundboard as the string excursion grows.
    // Let the very first edge through and recover gradually between notes.
    energy += engine.detection * (x * x - energy);
    // Round the -33.6 dB power threshold down so borderline samples
    // still follow the full logarithmic curve.
    constexpr float quietPower = .000436f;
    const float target = energy < quietPower ? 0.f
                                             : .82f * std::max (0.f, 10.f * std::log10 (energy) + 33.6f);
    const float attack = engine.attack * (1.f + softness);
    reduction += (target - reduction) * (target > reduction ? attack : engine.release);
    edgeLow += engine.pickLowPass * (x - edgeLow);
    const float transient = std::clamp ((target - reduction) * .1f, 0.f, 1.f);
    const float pluck = x - .65f * softness * transient * (x - edgeLow);

    // The bridge and soundboard are independent cascades. Interleave
    // their stages so each can progress while the other waits for a tap.
    double top = reduction == 0.f ? pluck : pluck * juce::Decibels::decibelsToGain (-reduction);
    double direct = x;
    static_assert (std::tuple_size_v<NylonResponse::Wood> >= std::tuple_size_v<NylonResponse::Pickup>);
    for (size_t i = 0; i < pickup.size(); ++i)
    {
        top = wood[i].tick (top);
        direct = pickup[i].run (direct);
    }
    for (size_t i = pickup.size(); i < wood.size(); ++i)
        top = wood[i].tick (top);
    const float acoustic = (float) top * topLevel + (float) direct * pickupLevel;
    const float mixed = interpolate (x, acoustic, nylonAmount);
    return neutralTone ? mixed : filter (tone, mixed);
}

void Sheep::Delay::prepare (int length)
{
    data.resize ((size_t) std::max (2, length));
    clear();
}

void Sheep::Delay::push (float value)
{
    data[(size_t) cursor] = value;
    if (++cursor == (int) data.size()) cursor = 0;
    if (valid < (int) data.size()) ++valid;
}

float Sheep::Delay::past (int samples) const
{
    if (samples > valid) return 0;
    int index = cursor - samples;
    if (index < 0) index += (int) data.size();
    return data[(size_t) index];
}

float Sheep::Delay::tap (float samples) const
{
    const int whole = (int) samples;
    const float fraction = samples - whole;
    const float current = past (whole);
    return fraction == 0.f ? current : current + fraction * (past (whole + 1) - current);
}

void Sheep::Compressor::set (double rate, const Settings& v, bool first)
{
    target (mix, physical (compOn, v[compOn]), rate, first);
    target (makeup, juce::Decibels::decibelsToGain (physical (compMakeup, v[compMakeup])), rate, first);
    threshold = physical (compThreshold, v[compThreshold]);
    kneeStart = std::pow (10.f, (threshold - 3.f) * .1f);
    slope = 1.f - 1.f / physical (compRatio, v[compRatio]);
    attack = smoothing (rate, physical (compAttack, v[compAttack]));
    release = smoothing (rate, physical (compRelease, v[compRelease]));
    detectorSpeed = smoothing (rate, 2.5);
}

float Sheep::Compressor::gain (float level)
{
    // Linked short RMS detector and a 6 dB soft knee.
    detector += detectorSpeed * (level * level - detector);
    float requested = 0;
    if (detector > kneeStart)
    {
        float over = 10.f * std::log10 (detector) - threshold;
        if (over < 3.f) over = over <= -3.f ? 0.f : (over + 3.f) * (over + 3.f) / 12.f;
        requested = slope * over;
    }
    reduction += (requested - reduction) * (requested > reduction ? attack : release);
    const float gain = makeup.getNextValue() * juce::Decibels::decibelsToGain (-reduction);
    return interpolate (1.f, gain, mix.getNextValue());
}

void Sheep::Chorus::prepare (double rate)
{
    for (auto& delay : history) delay.prepare ((int) std::ceil (rate * .036) + 2);
}

void Sheep::Chorus::reset()
{
    for (auto& delay : history) delay.clear();
    phase = 0;
}

void Sheep::Chorus::set (double rate, const Settings& v, bool first)
{
    wetLevels (dryGain, mix, v[chorusOn] >= .5f ? percent (v, chorusMix) : 0.f, rate, first, .015);
    target (increment, (float) (tau * physical (chorusRate, v[chorusRate]) / rate), rate, first);
    target (centre, (float) (rate * .001 * physical (chorusDelay, v[chorusDelay])), rate, first, .055);
    target (excursion, (float) (rate * .0045 * percent (v, chorusDepth)), rate, first, .04);
    target (width, percent (v, chorusWidth), rate, first);
}

void Sheep::Chorus::process (float& left, float& right, bool stereoOut)
{
    const float dryDelay = 1.f + centre.getNextValue();
    const float depth = excursion.getNextValue();
    const float wet = mix.getNextValue(), dry = dryGain.getNextValue();
    const double separation = width.getNextValue() * 1.25;
    history[0].push (left);
    const float a = history[0].tap (dryDelay + depth * (float) std::sin (phase));
    left = dry * left + wet * a;
    if (stereoOut)
    {
        history[1].push (right);
        const float b = history[1].tap (dryDelay + depth * (float) std::sin (phase + separation));
        right = dry * right + wet * b;
    }
    else right = left;
    advancePhase();
}

void Sheep::Chorus::advancePhase()
{
    phase += increment.getNextValue();
    if (phase >= tau) phase -= tau;
}

void Sheep::Room::prepare (double rate)
{
    constexpr double lengths[] { .02971, .03437, .03881, .04339, .04817, .05303, .05993, .06623 };
    for (size_t i = 0; i < network.size(); ++i)
        network[i].prepare (juce::roundToInt (lengths[i] * rate));
    constexpr double diffusers[2][3] { { .00211, .00473, .00929 }, { .00293, .00557, .00773 } };
    for (size_t ch = 0; ch < inputs.size(); ++ch)
    {
        inputs[ch].pre.prepare ((int) std::ceil (rate * .080) + 3);
        for (size_t i = 0; i < inputs[ch].diffusion.size(); ++i)
            inputs[ch].diffusion[i].prepare (juce::roundToInt (rate * diffusers[ch][i]));
    }
    highPass = lowPass (rate, 155.);
}

void Sheep::Room::reset()
{
    for (auto& line : network) line.clear();
    damped.fill (0);
    for (auto& input : inputs)
    {
        input.pre.clear();
        input.low = 0;
        for (auto& stage : input.diffusion) stage.clear();
    }
}

void Sheep::Room::set (double rate, const Settings& v, bool first)
{
    wetLevels (dryGain, mix, v[verbOn] >= .5f ? percent (v, verbMix) : 0.f, rate, first, .026);
    target (preDelay, (float) (.001 * rate * physical (verbPreDelay, v[verbPreDelay])), rate, first, .12);
    target (width, percent (v, verbWidth), rate, first);
    const auto colour = percent (v, verbTone);
    target (damping, lowPass (rate, 1200. * std::pow (10., colour)), rate, first);
}

void Sheep::Room::setDecay (double rate, double decay, bool first)
{
    for (size_t i = 0; i < network.size(); ++i)
    {
        // Calibrate each path to the same low-frequency RT60.
        const double seconds = (double) network[i].data.size() / rate;
        target (feedback[i], (float) std::pow (.001, seconds / decay), rate, first, .045);
    }
    changingDecay = true;
}

float Sheep::Room::Input::diffuse (float sample, float delay, float highPass)
{
    low += (sample - low) * highPass;
    pre.push (sample - low);
    float x = pre.tap (1.f + delay);
    for (auto& stage : diffusion)
    {
        const float previous = stage.oldest();
        const float y = previous - .63f * x;
        stage.push (x + .63f * y);
        x = y;
    }
    return x;
}

void Sheep::Room::process (float& left, float& right, bool stereoOut)
{
    const float delay = preDelay.getNextValue();
    const float a = inputs[0].diffuse (left, delay, highPass);
    const float b = inputs[1].diffuse (right, delay, highPass);
    const float damp = damping.getNextValue();
    if (changingDecay)
    {
        changingDecay = false;
        for (size_t i = 0; i < gains.size(); ++i)
        {
            gains[i] = feedback[i].getNextValue();
            changingDecay |= feedback[i].isSmoothing();
        }
    }
    for (size_t i = 0; i < network.size(); ++i)
        damped[i] += damp * (network[i].oldest() - damped[i]);
    const auto& path = damped;
    const float l = .42f * a + .48f * (path[0] - path[2] + path[5] - path[7]);
    const float r = .42f * b + .48f * (path[1] - path[3] - path[4] + path[6]);

    // Orthogonal 8-way feedback. Normalising by sqrt(8) keeps the feedback
    // below unity for every decay time and sample rate.
    std::array<float, 8> feed;
   #if JUCE_INTEL && JUCE_64BIT
    // Keep the same three butterfly stages as the scalar network.
    const auto four = [] (__m128 values)
    {
        const auto even = _mm_shuffle_ps (values, values, _MM_SHUFFLE (2, 0, 2, 0));
        const auto odd = _mm_shuffle_ps (values, values, _MM_SHUFFLE (3, 1, 3, 1));
        const auto pairs = _mm_unpacklo_ps (_mm_add_ps (even, odd), _mm_sub_ps (even, odd));
        const auto next = _mm_movehl_ps (pairs, pairs);
        return _mm_movelh_ps (_mm_add_ps (pairs, next), _mm_sub_ps (pairs, next));
    };
    const auto first = four (_mm_loadu_ps (path.data()));
    const auto second = four (_mm_loadu_ps (path.data() + 4));
    auto input = [&] (int offset, __m128 drive, __m128 loop)
    {
        const auto decay = _mm_loadu_ps (gains.data() + offset);
        const auto feedbackSignal = _mm_mul_ps (_mm_mul_ps (_mm_set1_ps (.35355339f), loop), decay);
        _mm_storeu_ps (feed.data() + offset, _mm_add_ps (_mm_mul_ps (_mm_set1_ps (.40f), drive), feedbackSignal));
    };
    input (0, _mm_setr_ps (a, b, b, -a), _mm_add_ps (first, second));
    input (4, _mm_setr_ps (-b, a, -a, -b), _mm_sub_ps (first, second));
   #else
    auto values = damped;
    auto butterfly = [&values] (size_t i, size_t j)
    {
        const float x = values[i], y = values[j];
        values[i] = x + y;
        values[j] = x - y;
    };
    for (size_t i = 0; i < 8; i += 4)
    {
        butterfly (i, i + 1);
        butterfly (i + 2, i + 3);
        butterfly (i, i + 2);
        butterfly (i + 1, i + 3);
    }
    for (size_t i = 0; i < 4; ++i) butterfly (i, i + 4);
    const float excitation[8] { a, b, b, -a, -b, a, -a, -b };
    for (size_t i = 0; i < network.size(); ++i)
        feed[i] = .40f * excitation[i] + .35355339f * values[i] * gains[i];
   #endif
    for (size_t i = 0; i < network.size(); ++i)
        network[i].push (feed[i]);
    const float mid = .5f * (l + r);
    const float side = stereoOut ? .5f * (l - r) * width.getNextValue() : 0;
    const float wet = mix.getNextValue(), dry = dryGain.getNextValue();
    left = dry * left + wet * (mid + side);
    right = dry * right + wet * (mid - side);
}

void Sheep::prepare (double sampleRate, int outputChannels)
{
    rate = sampleRate;
    channels = outputChannels;
    pickLowPass = lowPass (rate, 1120.);
    detection = smoothing (rate, .5);
    attack = smoothing (rate, 3.75);
    release = smoothing (rate, 116.);
    doubler.prepare (rate);
    chorus.prepare (rate);
    room.prepare (rate);
    reset();
}

void Sheep::reset()
{
    compressor = {};
    doubler.reset();
    chorus.reset();
    room.reset();
    fresh = true;
}

void Sheep::configure (const Settings& v)
{
    if (! fresh && std::equal (v.begin() + modelOn, v.end(), previous.begin() + modelOn)) return;
    auto changed = [&] (int begin, int end)
    {
        return fresh || ! std::equal (v.begin() + begin, v.begin() + end, previous.begin() + begin);
    };
    if (changed (modelOn, sheepDouble) || changed (body, compOn))
    {
        // NYLON and BLEND only move the mix. Retain the current filter
        // targets, including any tone sweep still underway.
        if (changed (sheepLow, sheepDouble) || changed (body, bridge))
            curve.configure (rate, v);
        else
            curve.updateMix (v);
        const bool restart = fresh || ! active (model);
        if (restart)
        {
            strings = {};
            separateStrings = false;
        }
        target (model, curve.enabled ? 1.f : 0.f, rate, fresh);
        target (amount, curve.amount, rate, restart);
        target (woodGain, curve.woodGain, rate, restart);
        target (bridgeGain, curve.bridgeGain, rate, restart);
        target (softness, percent (v, soften) - .64f, rate, restart);
        const int ramp = restart ? 0 : juce::roundToInt (rate * .015);
        strings[0].set (curve, ramp);
        if (separateStrings) strings[1].set (curve, ramp);
    }
    if (changed (sheepDouble, body))
        doubler.configure (channels == 2 && v[sheepDouble] >= .5f, physical (sheepSpread, v[sheepSpread]), fresh);
    if (changed (compOn, verbOn)) compressor.set (rate, v, fresh);
    if (changed (chorusOn, controlCount)) chorus.set (rate, v, fresh);
    if (changed (verbOn, verbDecay) || changed (verbPreDelay, chorusOn))
        room.set (rate, v, fresh);
    if (fresh || v[verbDecay] != previous[verbDecay])
        room.setDecay (rate, physical (verbDecay, v[verbDecay]), fresh);
    // Once a control moves, run its smoothing ramps even on a silent track.
    waitingForInput = fresh;
    previous = v;
    fresh = false;
}

void Sheep::process (juce::AudioBuffer<float>& audio, int count, int inputVoices)
{
    const bool stereoOut = channels == 2;
    auto* l = audio.getWritePointer (0);
    auto* r = stereoOut ? audio.getWritePointer (1) : nullptr;
    const bool useModel = active (model);
    const bool useCompressor = active (compressor.mix);
    const bool useChorus = active (chorus.mix);
    const bool useRoom = active (room.mix);
    // At transport start there is no tail yet. Advance only the chorus
    // clock until the first signal arrives, including on a stereo DI.
    if (waitingForInput)
    {
        waitingForInput = audio.getMagnitude (0, 0, count) == 0.f
                       && (inputVoices == 1 || audio.getMagnitude (1, 0, count) == 0.f);
        if (waitingForInput)
        {
            if (useChorus)
                for (int i = 0; i < count; ++i) chorus.advancePhase();
            if (stereoOut && inputVoices == 1) audio.clear (1, 0, count);
            return;
        }
    }
    // A stereo insert often carries one DI duplicated by the host. Share
    // the model until the first different block, then fork all filter,
    // detector and ramp state before processing either channel. Equal
    // samples later on can still have different histories.
    if (useModel && inputVoices == 2 && ! separateStrings && ! std::equal (l, l + count, r))
    {
        strings[1] = strings[0];
        separateStrings = true;
    }
    const bool modelRight = separateStrings && inputVoices == 2;
    const bool protectPeaks = useModel || useCompressor || useChorus || useRoom || (stereoOut && doubler.isActive());
    for (int i = 0; i < count; ++i)
    {
        float left = l[i];
        float right = inputVoices == 2 ? r[i] : left;
        const float direct = .5f * (left + right);
        if (useModel)
        {
            const float depth = amount.getNextValue();
            const float top = woodGain.getNextValue();
            const float pickup = bridgeGain.getNextValue();
            const float loss = softness.getNextValue();
            const float wet = model.getNextValue();
            left = interpolate (left, strings[0].tick (left, *this, depth, top, pickup, loss), wet);
            right = modelRight
                ? interpolate (right, strings[1].tick (right, *this, depth, top, pickup, loss), wet) : left;
        }
        if (useCompressor)
        {
            const float gain = compressor.gain (std::max (std::abs (left), std::abs (right)));
            left *= gain;
            right *= gain;
        }
        if (stereoOut) doubler.process (left, right, direct);
        if (useChorus) chorus.process (left, right, stereoOut);
        if (useRoom) room.process (left, right, stereoOut);
        l[i] = protectPeaks ? limitPeak (left) : left;
        if (stereoOut) r[i] = protectPeaks ? limitPeak (right) : right;
    }
    if (useCompressor && ! active (compressor.mix)) compressor.detector = compressor.reduction = 0;
    if (useChorus && ! active (chorus.mix)) chorus.reset();
    if (useRoom && ! active (room.mix)) room.reset();
}
}
