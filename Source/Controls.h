#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <cmath>

namespace fjord
{
enum Control
{
    power, bypass, input, output, loFi, matchOn, amount, smooth,
    shapeOn, gate, chug, frequency, pitchOn, whammy, thicken, pitchCut,
    cleanse, latency, parallel, dirt, ampOn, drive, low, mid, high, presence,
    cabOn, loCut, hiCut, stereo, doubleOn, spread,
    referenceOn, referenceAmount, referenceSmooth,
    voiceMode, modelOn, nylon, sheepLow, sheepMid, sheepHigh, sheepPresence,
    sheepDouble, sheepSpread, body, soften, bridge,
    compOn, compThreshold, compRatio, compAttack, compRelease, compMakeup,
    verbOn, verbMix, verbDecay, verbPreDelay, verbTone, verbWidth,
    chorusOn, chorusMix, chorusRate, chorusDepth, chorusDelay, chorusWidth,
    warmOn, warmA, warmB, warmDepth,
    controlCount
};
using Settings = std::array<float, controlCount>;

enum class Unit { toggle, percent, trim, tone, semitones, threshold, crossover, hertz, spacing, mode, scaled };
constexpr std::array<int, 3> spreadTimes { 6, 12, 24 };
constexpr int nearestSpreadIndex (float ms)
{
    // At the midpoints, prefer the standard 12 ms position.
    return ms < 9.f ? 0 : ms <= 18.f ? 1 : 2;
}

struct ControlInfo
{
    const char* id;
    const char* name;
    float initial;
    Unit unit;
    float minimum = 0, maximum = 1, interval = 1;
    int decimals = 0;
    const char* suffix = "";
};

constexpr std::array<ControlInfo, controlCount> controls {{
    { "power", "Power", 1, Unit::toggle },
    { "host_bypass", "Host Bypass", 0, Unit::toggle },
    { "input_gain", "Input Gain", 0.5f, Unit::trim },
    { "output_gain", "Output Gain", 0.5f, Unit::trim },
    { "lofi", "Lo-Fi", 0, Unit::toggle },
    { "tone_power", "Tone Matching Power", 1, Unit::toggle },
    { "tone_amount", "Tone Matching Amount", 0.30f, Unit::percent },
    { "tone_smooth", "Tone Matching Smooth", 0.80f, Unit::percent },
    { "tighten_power", "Shape Power", 1, Unit::toggle },
    { "tighten_gate", "Tighten Gate", 0.29215711355f, Unit::threshold },
    { "tighten_chug", "Tighten Chug", 0.31f, Unit::percent },
    { "tighten_freq", "Tighten Frequency", 0.52310782671f, Unit::crossover },
    { "pitch_power", "Pitch Power", 1, Unit::toggle },
    { "pitch_whammy", "Pitch Whammy", 0.5f, Unit::semitones },
    { "pitch_thicken", "Pitch Thicken", 0, Unit::percent },
    { "pitch_hi_cut", "Pitch Hi-Cut", 0.3374274075f, Unit::hertz },
    { "pitch_cleanse", "Pitch Cleanse", 0, Unit::toggle },
    { "pitch_latency", "Pitch Latency", 0, Unit::toggle },
    { "thicken_parallel", "Thicken Amp Parallel", 0, Unit::toggle },
    { "low_dirt", "Low Dirt", 0, Unit::percent },
    { "amp_power", "Amplifier Power", 1, Unit::toggle },
    { "amp_drive", "Amp Drive", 0.5f, Unit::percent },
    { "amp_lo", "Amp Lo", 0.5f, Unit::tone },
    { "amp_mid", "Amp Mid", 0.5f, Unit::tone },
    { "amp_hi", "Amp Hi", 0.5f, Unit::tone },
    { "amp_presence", "Amp Presence", 0.5f, Unit::tone },
    { "cab_power", "Cab Power", 1, Unit::toggle },
    { "lo_cut", "Lo-Cut", 0, Unit::hertz },
    { "hi_cut", "Hi-Cut", 1, Unit::hertz },
    { "mono_stereo", "Mono/Stereo Toggle", 1, Unit::toggle },
    { "double_on", "Double", 0, Unit::toggle },
    { "double_spread", "Double Spread", .5f, Unit::spacing },
    { "reference_on", "Reference EQ", 1, Unit::toggle },
    { "reference_amount", "Reference Amount", .7f, Unit::percent },
    { "reference_smooth", "Reference Smooth", .35f, Unit::percent },

    { "voice_mode", "Mode", 0, Unit::mode },
    { "sheep_model", "Sheep Model", 1, Unit::toggle },
    { "sheep_nylon", "Nylon", 1, Unit::percent },
    { "sheep_low", "Sheep Low", .50f, Unit::tone },
    { "sheep_mid", "Sheep Mid", .59f, Unit::tone },
    { "sheep_high", "Sheep High", .61f, Unit::tone },
    { "sheep_presence", "Sheep Presence", .84f, Unit::tone },
    { "sheep_double", "Sheep Double", 0, Unit::toggle },
    { "sheep_spread", "Sheep Double Spread", .50f, Unit::spacing },
    { "sheep_body", "Body", .62f, Unit::percent },
    { "sheep_soften", "Soften", .64f, Unit::percent },
    { "sheep_bridge", "Bridge Blend", .30f, Unit::percent },

    { "comp_on", "Compressor", 0, Unit::toggle },
    { "comp_threshold", "Comp Threshold", .50f, Unit::scaled, -42, -6, .5f, 1, " dB" },
    { "comp_ratio", "Comp Ratio", .20f, Unit::scaled, 1, 8, .1f, 1, ":1" },
    { "comp_attack", "Comp Attack", .22f, Unit::scaled, 1, 51, 1, 0, " ms" },
    { "comp_release", "Comp Release", .25f, Unit::scaled, 30, 470, 5, 0, " ms" },
    { "comp_makeup", "Comp Makeup", .20f, Unit::scaled, 0, 12, .1f, 1, " dB" },

    { "verb_on", "Reverb", 1, Unit::toggle },
    { "verb_mix", "Reverb Mix", .23f, Unit::percent },
    { "verb_decay", "Reverb Decay", .375f, Unit::scaled, .3f, 8.3f, .1f, 1, " s" },
    { "verb_predelay", "Reverb Pre-delay", .25f, Unit::scaled, 0, 80, 1, 0, " ms" },
    { "verb_tone", "Reverb Tone", .48f, Unit::percent },
    { "verb_width", "Reverb Width", .84f, Unit::percent },

    { "chorus_on", "Chorus", 0, Unit::toggle },
    { "chorus_mix", "Chorus Mix", .22f, Unit::percent },
    { "chorus_rate", "Chorus Rate", .14f, Unit::scaled, .10f, 2.60f, .01f, 2, " Hz" },
    { "chorus_depth", "Chorus Depth", .42f, Unit::percent },
    { "chorus_delay", "Chorus Delay", .40f, Unit::scaled, 8, 28, .1f, 1, " ms" },
    { "chorus_width", "Chorus Width", .82f, Unit::percent },

    // Append WORM controls so existing host indices and automation stay intact.
    { "warm_on", "Warm Saturation", 0, Unit::toggle },
    { "warm_a", "Warm Edge A", .33333334f, Unit::hertz },
    { "warm_b", "Warm Edge B", .6666667f, Unit::hertz },
    { "warm_depth", "Warm Depth", .40f, Unit::percent }
}};

constexpr float gateCurve = 0.4594316f;
inline float physical (int index, float raw)
{
    raw = juce::jlimit (0.0f, 1.0f, raw);
    const auto& spec = controls[(size_t) index];
    switch (spec.unit)
    {
        case Unit::scaled:    return spec.minimum + spec.interval * std::round (raw * (spec.maximum - spec.minimum) / spec.interval);
        case Unit::mode:
        case Unit::toggle:    return raw >= 0.5f ? 1.0f : 0.0f;
        case Unit::percent:   return std::round (100 * raw);
        case Unit::trim:      return 0.1f * std::round (600 * raw - 300);
        case Unit::tone:      return std::round (100.f * raw) / 10.f;
        case Unit::spacing:   return (float) spreadTimes[(size_t) juce::roundToInt (2.f * raw)];
        case Unit::semitones: return 0.1f * std::round (480 * raw - 240);
        case Unit::threshold: return std::round (88 * std::pow (raw, gateCurve) - 100);
        case Unit::crossover: return 20 * std::pow (125.0f, raw);
        case Unit::hertz:     return 20 * std::pow (1000.0f, raw);
    }
    return raw;
}

inline float normalise (int index, float value)
{
    const auto& spec = controls[(size_t) index];
    if (! std::isfinite (value)) return spec.initial;
    switch (spec.unit)
    {
        case Unit::scaled:    return std::clamp ((value - spec.minimum) / (spec.maximum - spec.minimum), 0.f, 1.f);
        case Unit::mode:
        case Unit::toggle:    return value >= 0.5f ? 1.0f : 0.0f;
        case Unit::percent:   return std::clamp (value * .01f, 0.0f, 1.0f);
        case Unit::trim:      return std::clamp (value / 60 + .5f, 0.0f, 1.0f);
        case Unit::tone:      return std::round (std::clamp (value, 0.f, 10.f) * 10.f) / 100.f;
        case Unit::spacing:   return .5f * nearestSpreadIndex (value);
        case Unit::semitones: return std::clamp (value / 48 + .5f, 0.0f, 1.0f);
        case Unit::threshold: return std::pow (std::clamp ((value + 100) / 88, 0.0f, 1.0f), 1 / gateCurve);
        case Unit::crossover: return std::log (std::clamp (value / 20, 1.0f, 125.0f)) / std::log (125.0f);
        case Unit::hertz:     return std::log (std::clamp (value / 20, 1.0f, 1000.0f)) / std::log (1000.0f);
    }
    return spec.initial;
}

inline juce::String display (int index, float raw)
{
    using juce::String;
    if ((index == loCut && raw <= .000001f) || (index == hiCut && raw >= .999999f))
        return "Off";
    const float v = physical (index, raw);
    const auto& spec = controls[(size_t) index];
    switch (spec.unit)
    {
        case Unit::mode:      return v > 0 ? "Sheep" : "Worm";
        case Unit::scaled:    return String (v, spec.decimals) + spec.suffix;
        case Unit::toggle:    return v > 0 ? "On" : "Off";
        case Unit::percent:   return String ((int) v) + "%";
        case Unit::trim:      return (v > 0 ? "+" : "") + String (v == 0 ? 0.0f : v, 1) + "dB";
        case Unit::tone:      return String (v, 1);
        case Unit::spacing:   return String ((int) v) + " ms";
        case Unit::semitones: return String (v == 0 ? 0.0f : v, 1) + "st";
        case Unit::threshold: return String ((int) v) + "dB";
        case Unit::hertz:
        case Unit::crossover: return v >= 1000 ? String (v / 1000, 1) + "kHz" : String ((int) v) + "Hz";
    }
    return {};
}

inline float parse (int index, const juce::String& text)
{
    auto str = text.trim().toLowerCase();
    if (index == voiceMode) return str == "sheep" || str == "1" ? 1.f : 0.f;
    if (str == "on" || str == "stereo") return 1.0f;
    if (str == "off" || str == "mono") return index == hiCut ? 1.0f : 0.0f;
    if (! str.containsAnyOf ("0123456789")) return controls[(size_t) index].initial;
    auto value = str.replaceCharacter (',', '.').getFloatValue();
    if (str.containsChar ('k')) value *= 1000;
    return normalise (index, value);
}
}
