#include "AmpTone.h"
#include <algorithm>
#include <cmath>
#include <complex>

namespace fjord
{
double AmpTone::dot (const Vector& x, const Vector& y) noexcept
{
    return x[0] * y[0] + x[1] * y[1] + x[2] * y[2];
}

void AmpTone::Network::advance (Vector& state, const Vector& voltage) const noexcept
{
    for (size_t i = 0; i < 3; ++i)
        state[i] += dot (update[i], voltage);
}

AmpTone::Network AmpTone::solve (double bass, double mid, double treble) const
{
    // An unloaded three-capacitor tone stack. The slope resistor feeds
    // both bass and mid branches. The treble wiper picks a voltage between
    // the top of the treble pot and the common bass/mid return.
    constexpr double treblePot = 250000, midPot = 33000, slope = 47000;
    const double bassResistance = 330000 * std::expm1 (3.2 * bass) / std::expm1 (3.2);
    const double midTap = midPot * mid * (.55 + .45 * mid);
    const double trebleTap = treblePot * (.035 + .94 * treble * (.5 + .5 * treble));
    const double common = bassResistance + midPot;

    // Trapezoidal capacitor equivalents. The symmetric loop-impedance
    // matrix is [a b c; b d e; c e f]. Invert only on a knob change.
    const Vector k { .5 / (rate * 330.e-12), .5 / (rate * 12.e-9), .5 / (rate * 22.e-9) };
    const double a = treblePot + common + k[0], b = common, c = midTap;
    const double d = slope + common + k[1], e = slope + midTap, f = e + k[2];
    const double aa = d * f - e * e, ab = c * e - b * f, ac = b * e - c * d;
    const double bb = a * f - c * c, bc = b * c - a * e, cc = a * d - b * b;
    const double invDet = 1.0 / (a * aa + b * ab + c * ac);
    const Vector cofactor[] { { aa, ab, ac }, { ab, bb, bc }, { ac, bc, cc } };
    const Vector wiper { common + trebleTap, common, midTap };
    Network result;
    result.neutral = bass == .5 && mid == .5 && treble == .5;
    for (size_t i = 0; i < 3; ++i)
    {
        result.output[i] = dot (wiper, cofactor[i]) * invDet;
        for (size_t j = 0; j < 3; ++j)
            result.update[i][j] = 2 * k[i] * cofactor[i][j] * invDet;
    }
    return result;
}

void AmpTone::prepare (double sampleRate)
{
    rate = sampleRate;
    reference = solve (.5, .5, .5);
    // A small parallel direct path bounds the DC gain of the noon inverse.
    referenceGain = 1.0 / (bleed + dot (reference.output, { 1, 1, 1 }));
    attack = 1 - std::exp (-1 / (.003 * rate));
    release = 1 - std::exp (-1 / (.065 * rate));
    ramp = std::max (1, (int) std::round (.015 * rate));
    set (.5f, .5f, .5f, .5f, true);
}

void AmpTone::set (float bass, float mid, float treble, float presence, bool immediate)
{
    from = current;
    target.circuit = solve (bass, mid, treble);
    const double feedback = std::pow (10., -.9 * (presence - .5));
    target.feedbackGain = feedback - 1;
    target.pole = std::tan (3.141592653589793 * std::min (.42, 3300 / rate)) * std::pow (feedback, .65);
    remaining = immediate ? 0 : ramp;
    if (immediate) current = target;
}

AmpTone::Block AmpTone::render (Frame* scratch, int count) noexcept
{
    // Both amp voices share one steady circuit. Only fill the per-sample
    // buffer for blocks that actually contain a control transition.
    if (remaining == 0) return { &current, 0 };
    for (int i = 0; i < count; ++i) scratch[i] = next();
    return { scratch, 1 };
}

const AmpTone::Frame& AmpTone::next() noexcept
{
    if (remaining == 0) return current;
    if (--remaining == 0) return current = target;
    const double blend = 1.0 - (double) remaining / ramp;
    const auto interpolate = [blend] (double a, double b) { return a + blend * (b - a); };
    for (size_t i = 0; i < 3; ++i)
    {
        current.circuit.output[i] = interpolate (from.circuit.output[i], target.circuit.output[i]);
        for (size_t j = 0; j < 3; ++j)
            current.circuit.update[i][j] = interpolate (from.circuit.update[i][j], target.circuit.update[i][j]);
    }
    current.circuit.neutral = from.circuit.neutral && target.circuit.neutral;
    current.feedbackGain = interpolate (from.feedbackGain, target.feedbackGain);
    current.pole = interpolate (from.pole, target.pole);
    return current;
}

double AmpTone::correction (StackState& state, const Network& circuit, double sample) const noexcept
{
    // The original calibration already contains the amp's noon response.
    // Recover the drive voltage that would give this sample at noon, then
    // take only the difference made by the current wiper positions.
    const double drive = (sample + dot (reference.output, state.reference)) * referenceGain;
    const Vector nominal { drive - state.reference[0], drive - state.reference[1], drive - state.reference[2] };
    // At noon both circuits have identical capacitor voltages until the
    // first knob move. Keep that history for the start of the sweep.
    if (state.linked)
    {
        if (circuit.neutral)
        {
            reference.advance (state.reference, nominal);
            return 0.;
        }
        state.actual = state.reference;
        state.linked = false;
    }
    const Vector actual { drive - state.actual[0], drive - state.actual[1], drive - state.actual[2] };
    reference.advance (state.reference, nominal);
    circuit.advance (state.actual, actual);
    return dot (circuit.output, actual) - dot (reference.output, nominal);
}

void AmpTone::trackNoon (Channel& ch, float input, float clipped) const noexcept
{
    // Both corrections are zero until the first tone sweep. Advance the
    // independent capacitor histories together, off the clipping dependency.
    auto& a = ch.loading.reference;
    auto& b = ch.stack.reference;
    const double x = (input + dot (reference.output, a)) * referenceGain;
    const double y = (clipped + dot (reference.output, b)) * referenceGain;
    const Vector u { x - a[0], x - a[1], x - a[2] };
    const Vector v { y - b[0], y - b[1], y - b[2] };
    reference.advance (a, u);
    reference.advance (b, v);
}

float AmpTone::beforeClip (Channel& ch, const Frame& frame, float sample) const noexcept
{
    // Partial interstage loading changes which part of the note clips first.
    return (float) (sample + loadFraction * correction (ch.loading, frame.circuit, sample));
}

float AmpTone::afterClip (Channel& ch, const Frame& frame, float sample) const noexcept
{
    return (float) (sample + correction (ch.stack, frame.circuit, sample));
}

float AmpTone::powerStage (Channel& ch, const Frame& frame, float sample) const noexcept
{
    // Solve y = x - k * highpass(y) at this sample. As the return gets
    // louder, less loop gain is available. k is relative to the noon loop.
    const double change = std::abs (sample) - ch.envelope;
    ch.envelope += change * (change > 0 ? attack : release);
    const double k = frame.feedbackGain / (1 + .85 * ch.envelope);
    const double high = (sample - ch.feedback) / (1 + frame.pole + k);
    ch.feedback += 2 * frame.pole * high;
    return (float) (sample - k * high);
}

double AmpTone::smallSignalGain (double frequencyHz) const noexcept
{
    // Evaluate the very same capacitor update matrix as the audio code.
    // For a unit sinusoid, ((z - 1)I + update) * voltage = (z - 1) * ones.
    using Complex = std::complex<double>;
    const auto step = std::polar (1., 2 * 3.141592653589793 * frequencyHz / rate) - 1.;
    const auto response = [step] (const Network& circuit)
    {
        Complex rows[3][4];
        for (size_t i = 0; i < 3; ++i)
        {
            for (size_t j = 0; j < 3; ++j) rows[i][j] = circuit.update[i][j];
            rows[i][i] += step;
            rows[i][3] = step;
        }
        for (size_t k = 0; k < 3; ++k)
        {
            for (size_t j = k + 1; j < 4; ++j) rows[k][j] /= rows[k][k];
            for (size_t i = 0; i < 3; ++i)
                if (i != k)
                    for (size_t j = k + 1; j < 4; ++j)
                        rows[i][j] -= rows[i][k] * rows[k][j];
        }
        Complex sum = bleed;
        for (size_t i = 0; i < 3; ++i) sum += circuit.output[i] * rows[i][3];
        return sum;
    };
    const auto stack = response (current.circuit) / response (reference);
    const auto loading = 1. + loadFraction * (stack - 1.);
    // Presence at low level (envelope = 0). Actual feedback relaxes on
    // loud notes, and the clipping stage is level-dependent.
    const auto high = step / ((1. + current.pole + current.feedbackGain) * step + 2. * current.pole);
    return std::abs (loading * stack * (1. - current.feedbackGain * high));
}
}
