#include "Amp.h"

namespace fjord
{
using namespace juce;

namespace
{
constexpr int maximumStateSize = 40 * 1024 * 1024;

// JUCE's float parameter normally advertises continuous automation even
// when the range snaps. Expose the same positions to the DAW and editor.
class SteppedParameter final : public AudioParameterFloat
{
public:
    using AudioParameterFloat::AudioParameterFloat;
    int getNumSteps() const override { return 1 + roundToInt (1.f / getNormalisableRange().interval); }
    bool isDiscrete() const override { return true; }
};

ValueTree readTree (const File& file)
{
    if (file.getSize() < 8 || file.getSize() > maximumStateSize)
        return {};
    FileInputStream stream (file);
    auto tree = ValueTree::readFromStream (stream);
    // Some factory revisions prepend both a user and a factory metadata tree.
    while (tree.hasType ("preset_data_tree") && ! stream.isExhausted())
        tree = ValueTree::readFromStream (stream);
    return tree;
}

bool importTone (const ValueTree& source, ToneCapture& capture)
{
    const auto sr = (double) source["source_sr_id"];
    if (sr < 8000 || sr > 768000)
        return false;
    ToneCurve power {};
    int valid = 0;
    for (int k = 0; k < 4; ++k)
    {
        auto property = source.getProperty (Identifier (String (k)));
        auto* bins = property.getArray();
        if (bins == nullptr || bins->size() < 64)
            continue;
        ++valid;
        for (size_t b = 0; b < power.size(); ++b)
        {
            double centre = bandHz[b] * 2 * bins->size() / sr;
            int first = jlimit (1, bins->size() - 1, roundToInt (centre * .77));
            int last = jlimit (first + 1, bins->size(), roundToInt (centre * 1.30));
            double sum = 0;
            for (int i = first; i < last; ++i)
            {
                double v = (double) bins->getReference (i);
                if (std::isfinite (v)) sum += v * v;
            }
            power[b] += (float) (sum / (last - first));
        }
    }
    if (valid == 0)
        return false;
    capture.setCurve (ToneCapture::correction (power), true);
    return true;
}
}

AmpProcessor::AmpProcessor() : liveEnabled (standalone())
{
    formats.registerBasicFormats();
    for (int i = 0; i < controlCount; ++i)
    {
        const auto& spec = controls[(size_t) i];
        ParameterID id { spec.id, i >= warmOn ? 2 : 1 };
        RangedAudioParameter* parameter = nullptr;
        if (spec.unit == Unit::toggle)
            parameter = new AudioParameterBool (id, spec.name, spec.initial > .5f);
        else if (spec.unit == Unit::mode)
            parameter = new AudioParameterChoice (id, spec.name, StringArray { "Worm", "Sheep" }, 0);
        else if (spec.unit == Unit::spacing)
        {
            StringArray labels;
            for (auto ms : spreadTimes) labels.add (String (ms) + " ms");
            parameter = new AudioParameterChoice (id, spec.name, labels, 1);
        }
        else
        {
            auto attributes = AudioParameterFloatAttributes()
                .withStringFromValueFunction ([i] (float v, int n)
                {
                    auto text = display (i, v);
                    return n > 0 ? text.substring (0, n) : text;
                })
                .withValueFromStringFunction ([i] (const String& text) { return parse (i, text); });
            if (spec.unit == Unit::tone || spec.unit == Unit::scaled)
            {
                // Derive the normalised grid from whole intervals. Dividing
                // 0.01f by 2.5f left AU Chorus Rate one ULP below its maximum.
                const auto intervals = spec.unit == Unit::tone ? 100 : roundToInt ((spec.maximum - spec.minimum) / spec.interval);
                const float step = 1.f / intervals;
                parameter = new SteppedParameter (id, spec.name, NormalisableRange<float> (0, 1, step),
                                                  spec.initial, attributes);
            }
            else
                parameter = new AudioParameterFloat (id, spec.name, NormalisableRange<float> (0, 1),
                                                     spec.initial, attributes);
        }
        params[(size_t) i] = parameter;
        addParameter (parameter);
    }
}

Engine::Timing AmpProcessor::timingFor (const Settings& v) const
{
    using Timing = Engine::Timing;
    if (! lowLatency()) return Timing::standard;
    if (v[voiceMode] >= .5f || v[pitchOn] < .5f) return Timing::direct;
    const auto interval = physical (whammy, v[whammy]);
    if (interval > 0) return Timing::up;
    if (interval < 0 || physical (thicken, v[thicken]) > 0) return Timing::down;
    return Timing::direct;
}

void AmpProcessor::setLowLatency (bool enabled)
{
    const ScopedLock lock (stateLock);
    const bool changed = liveEnabled.exchange (enabled) != enabled;
    if (! standalone())
    {
        // Track automation even with the editor closed. No timer or host
        // latency notifications from the audio callback.
        if (changed)
        {
            if (enabled) startTimerHz (50);
            else stopTimer();
        }
        refreshHostLatency();
    }
    if (changed) ++uiRevision;
}

void AmpProcessor::refreshHostLatency()
{
    const auto delay = engine.publishLatency (timingFor (parameterValues()));
    if (delay > 0 && delay != getLatencySamples()) setLatencySamples (delay);
}

void AmpProcessor::timerCallback()
{
    const ScopedTryLock lock (stateLock);
    if (lock.isLocked() && lowLatency()) refreshHostLatency();
}

void AmpProcessor::prepareToPlay (double sr, int)
{
    const ScopedLock lock (stateLock);
    singleInput.store (getTotalNumInputChannels() == 1);
    stereoOutput.store (getTotalNumOutputChannels() == 2);
    ++uiRevision;
    setLatencySamples (engine.prepare (sr, getTotalNumOutputChannels(), standalone() || lowLatency(),
                                       timingFor (parameterValues())));
}

void AmpProcessor::reset()
{
    engine.reset();
}

void AmpProcessor::processBlock (Samples& buffer, MidiBuffer&)         { render (buffer, false); }
void AmpProcessor::processBlockBypassed (Samples& buffer, MidiBuffer&) { render (buffer, true); }

void AmpProcessor::selectInputSource (InputSource source)
{
    inputSource.store (source);
    engine.inputAdjustment.state.store (InputAdjustment::idle);
    engine.capture.cancel();
    engine.reference.cancel();
    ++uiRevision;
}

bool AmpProcessor::routeMonoInput (Samples& buffer, Settings& values) const
{
    // A mono device or DAW bus supplies just one valid input. Copying it to
    // two output channels must not also feed it through the L+R summing path.
    if (getTotalNumInputChannels() == 1)
    {
        expandMono (buffer);
        values[stereo] = 1;
        return true;
    }
    if (! standalone() || buffer.getNumChannels() < 2) return false;

    const auto source = getInputSource();
    if (source == InputSource::mono1 || source == InputSource::mono2)
    {
        const int channel = source == InputSource::mono2 ? 1 : 0;
        buffer.copyFrom (1 - channel, 0, buffer, channel, 0, buffer.getNumSamples());
    }
    values[stereo] = source == InputSource::monoSum ? 0.f : 1.f;
    return source == InputSource::mono1 || source == InputSource::mono2;
}

void AmpProcessor::render (Samples& buffer, bool hostBypass)
{
    ScopedNoDenormals guard;
    auto values = parameterValues();
    const bool singleDI = routeMonoInput (buffer, values);
    engine.render (buffer, values, hostBypass, singleDI, timingFor (values));
}

Settings AmpProcessor::parameterValues() const
{
    Settings values;
    for (size_t i = 0; i < params.size(); ++i)
        values[i] = params[i]->getValue();
    return values;
}

void AmpProcessor::setValue (int i, float value)
{
    auto* param = params[(size_t) i];
    param->beginChangeGesture();
    param->setValueNotifyingHost (jlimit (0.f, 1.f, value));
    param->endChangeGesture();
}

void AmpProcessor::restoreDefaults()
{
    const ScopedLock lock (stateLock);
    engine.inputAdjustment.state.store (InputAdjustment::idle);
    const bool sheep = isSheep();
    for (int i = sheep ? modelOn : power; i < (sheep ? warmOn : voiceMode); ++i)
        setValue (i, controls[(size_t) i].initial);
    presetLabel = "Default";
    if (! sheep)
    {
        for (int i = warmOn; i < controlCount; ++i) setValue (i, controls[(size_t) i].initial);
        clearTone();
        clearReference();
        resetCab();
    }
    ++uiRevision;
}

bool AmpProcessor::applyCab (const MemoryBlock& bytes, const String& name)
{
    if (bytes.isEmpty() || bytes.getSize() > 16 * 1024 * 1024)
        return false;
    auto stream = std::make_unique<MemoryInputStream> (bytes, false);
    std::unique_ptr<AudioFormatReader> reader (formats.createReaderFor (std::move (stream)));
    if (! reader || reader->numChannels == 0 || reader->sampleRate < 8000 || reader->sampleRate > 384000)
        return false;
    auto length = (int) std::min (reader->lengthInSamples, (int64) (reader->sampleRate * 1.5));
    if (length <= 0)
        return false;
    Samples ir ((int) std::min (reader->numChannels, 2u), length);
    if (! reader->read (&ir, 0, length, 0, true, true))
        return false;
    for (int channel = 0; channel < ir.getNumChannels(); ++channel)
        for (int i = 0; i < length; ++i)
            if (! std::isfinite (ir.getSample (channel, i)))
                return false;
    if (ir.getMagnitude (0, length) < 1e-9f)
        return false;
    const ScopedLock lock (stateLock);
    irBytes = bytes;
    irLabel = name;
    engine.setCab (std::move (ir), reader->sampleRate);
    ++uiRevision;
    return true;
}

bool AmpProcessor::loadCab (const File& file)
{
    MemoryBlock data;
    return file.getSize() <= 16 * 1024 * 1024 && file.loadFileAsData (data)
        && applyCab (data, file.getFileNameWithoutExtension());
}

void AmpProcessor::resetCab()
{
    const ScopedLock lock (stateLock);
    irBytes.reset();
    irLabel.clear();
    engine.useInternalCab();
    ++uiRevision;
}

void AmpProcessor::learnTone()
{
    const ScopedLock lock (stateLock);
    engine.reference.cancel();
    engine.capture.begin();
    ++uiRevision;
}

bool AmpProcessor::setReference (const ToneCurve& target, const String& name, unsigned expectedRevision)
{
    const ScopedLock lock (stateLock);
    // Decoding can outlive a preset change, reset or A/B switch.
    if (engine.reference.revision.load() != expectedRevision || target == ToneCurve {}) return false;
    for (float value : target)
        if (! std::isfinite (value) || value < 0 || value > 1) return false;
    ToneCapture::Profile profile;
    profile.target = target;
    profile.hasTarget = true;
    referenceLabel = name;
    engine.reference.setProfile (profile);
    ++uiRevision;
    return true;
}

bool AmpProcessor::learnReference()
{
    const ScopedLock lock (stateLock);
    if (! engine.reference.readProfile().hasTarget) return false;
    engine.capture.cancel();
    engine.reference.begin();
    ++uiRevision;
    return true;
}

void AmpProcessor::clearReference()
{
    const ScopedLock lock (stateLock);
    referenceLabel.clear();
    engine.reference.setProfile ({});
    ++uiRevision;
}

String AmpProcessor::referenceName() const
{
    const ScopedLock lock (stateLock);
    return referenceLabel;
}

void AmpProcessor::clearTone()
{
    const ScopedLock lock (stateLock);
    profileLabel.clear();
    engine.capture.setCurve ({}, false);
    ++uiRevision;
}

String AmpProcessor::presetName() const   { const ScopedLock lock (stateLock); return presetLabel; }
String AmpProcessor::cabName() const      { const ScopedLock lock (stateLock); return irLabel; }
String AmpProcessor::profileName() const
{
    const ScopedLock lock (stateLock);
    return engine.capture.readProfile().learned ? String ("Learned") : profileLabel;
}

ValueTree AmpProcessor::snapshot() const
{
    const ScopedLock lock (stateLock);
    ValueTree state ("FjordAmp");
    state.setProperty ("version", 3, nullptr);
    state.setProperty ("name", presetLabel, nullptr);
    for (size_t i = 0; i < params.size(); ++i)
        state.setProperty (controls[i].id, params[i]->getValue(), nullptr);
    const auto tone = engine.capture.readProfile();
    if (tone.enabled)
    {
        state.setProperty ("toneName", tone.learned ? String ("Learned") : profileLabel, nullptr);
        for (size_t b = 0; b < tone.curve.size(); ++b)
            state.setProperty ("band" + String ((int) b), tone.curve[b], nullptr);
    }
    const auto ref = engine.reference.readProfile();
    if (ref.hasTarget)
    {
        ValueTree saved ("ReferenceEQ");
        saved.setProperty ("name", referenceLabel, nullptr);
        saved.setProperty ("measured", ref.enabled, nullptr);
        for (int i = 0; i < profileBands; ++i)
        {
            saved.setProperty ("target" + String (i), ref.target[(size_t) i], nullptr);
            saved.setProperty ("gain" + String (i), ref.curve[(size_t) i], nullptr);
        }
        state.addChild (saved, -1, nullptr);
    }
    if (! irBytes.isEmpty())
    {
        state.setProperty ("cabName", irLabel, nullptr);
        state.setProperty ("impulse", var (irBytes), nullptr);
    }
    return state;
}

bool AmpProcessor::restore (const ValueTree& tree, bool notify)
{
    const int version = tree["version"];
    if (! tree.hasType ("FjordAmp") || version < 1 || version > 3)
        return false;
    const ScopedLock lock (stateLock);
    auto bytes = tree.getProperty ("impulse");
    if (const auto* block = bytes.getBinaryData())
    {
        if (irBytes == *block)
            irLabel = tree["cabName"].toString();
        else if (! applyCab (*block, tree["cabName"].toString()))
            return false;
    }
    else if (! irBytes.isEmpty())
        resetCab();
    engine.inputAdjustment.state.store (InputAdjustment::idle);
    if (tree.hasProperty ("toneName"))
    {
        ToneCurve curve;
        for (size_t b = 0; b < curve.size(); ++b)
        {
            float v = (float) tree["band" + String ((int) b)];
            curve[b] = std::isfinite (v) ? jlimit (-12.f, 12.f, v) : 0.f;
        }
        profileLabel = tree["toneName"].toString();
        engine.capture.setCurve (curve, true);
    }
    else clearTone();
    const auto saved = tree.getChildWithName ("ReferenceEQ");
    ToneCapture::Profile ref;
    if (saved.isValid())
    {
        for (int i = 0; i < profileBands; ++i)
        {
            const float value = saved["target" + String (i)];
            const float gain = saved["gain" + String (i)];
            ref.target[(size_t) i] = std::isfinite (value) ? jlimit (0.f, 1.f, value) : 0.f;
            ref.curve[(size_t) i] = std::isfinite (gain) ? jlimit (-6.f, 6.f, gain) : 0.f;
        }
        ref.hasTarget = ref.target != ToneCurve {};
        ref.enabled = ref.hasTarget && (bool) saved["measured"];
    }
    referenceLabel = ref.hasTarget ? saved["name"].toString() : String();
    engine.reference.setProfile (ref);
    // Importing a legacy Worm preset must not overwrite Sheep. A full
    // project restore, however, must be deterministic on a reused instance.
    for (int i = 0; i < controlCount; ++i)
    {
        if (notify && version < 3 && i >= modelOn && i < warmOn) continue;
        const auto& spec = controls[(size_t) i];
        float value = version < 3 && i >= voiceMode ? spec.initial : (float) tree.getProperty (spec.id, spec.initial);
        value = std::isfinite (value) ? jlimit (0.f, 1.f, value) : spec.initial;
        if (version == 1 && tree.hasProperty ("double_spread"))
        {
            // 1.3 stored a continuous, normalised 0-30 ms delay. A zero
            // delay used to be transparent, even with Double switched on.
            if (i == spread) value = normalise (spread, value * 30.f);
            if (i == doubleOn && (float) tree["double_spread"] == 0.f) value = 0.f;
        }
        if (notify)
            setValue (i, value);
        else
            params[(size_t) i]->setValueNotifyingHost (value);
    }
    presetLabel = tree["name"].toString();
    ++uiRevision;
    return true;
}

bool AmpProcessor::loadAfx (const ValueTree& tree, bool toneOnly)
{
    auto source = tree.hasType ("source_tree_id") ? tree : tree.getChildWithName ("source_tree_id");
    const ScopedLock lock (stateLock);
    if (toneOnly)
    {
        if (! importTone (source, engine.capture))
            return false;
        ++uiRevision;
        return true;
    }
    if (tree.getChildWithName ("PARAM").isValid() == false)
        return false;
    Settings imported;
    for (size_t i = 0; i < imported.size(); ++i)
        imported[i] = controls[i].initial;
    int found = 0;
    for (auto child : tree)
    {
        bool hidden = child.hasType ("hidden_param");
        if (! hidden && ! child.hasType ("PARAM"))
            continue;
        String key = child[hidden ? "param_name" : "id"].toString();
        float value = (float) child[hidden ? "param_val" : "value"];
        if (! std::isfinite (value)) continue;
        for (int i = 0; i < voiceMode; ++i)
        {
            if (key == controls[(size_t) i].id)
            {
                // Factory .afx stores the original bipolar tone values in dB.
                imported[(size_t) i] = controls[(size_t) i].unit == Unit::tone
                    ? jlimit (0.f, 1.f, .5f + value / 24.f) : normalise (i, value);
                ++found;
                break;
            }
        }
    }
    if (found == 0)
        return false;
    engine.inputAdjustment.state.store (InputAdjustment::idle);
    clearReference();
    for (int i = 0; i <= voiceMode; ++i)
        setValue (i, imported[(size_t) i]);
    for (int i = warmOn; i < controlCount; ++i) setValue (i, imported[(size_t) i]);
    resetCab();
    if (importTone (source, engine.capture))
        profileLabel = "Preset";
    else clearTone();
    return true;
}

bool AmpProcessor::loadTone (const File& file)
{
    auto tree = readTree (file);
    const ScopedLock lock (stateLock);
    if (! loadAfx (tree, true))
        return false;
    profileLabel = file.getFileNameWithoutExtension();
    return true;
}

bool AmpProcessor::openPreset (const File& file)
{
    auto state = readTree (file);
    const ScopedLock lock (stateLock);
    if (! (state.hasType ("FjordAmp") ? restore (state, true) : loadAfx (state, false)))
        return false;
    presetLabel = file.getFileNameWithoutExtension();
    ++uiRevision;
    return true;
}

bool AmpProcessor::savePreset (const File& file)
{
    auto state = snapshot();
    auto label = file.getFileNameWithoutExtension();
    state.setProperty ("name", label, nullptr);
    MemoryOutputStream stream;
    state.writeToStream (stream);
    if (! file.replaceWithData (stream.getData(), stream.getDataSize()))
        return false;
    const ScopedLock lock (stateLock);
    presetLabel = label;
    ++uiRevision;
    return true;
}

bool AmpProcessor::switchSound (bool useB)
{
    const ScopedLock lock (stateLock);
    if (useB == bankB.load()) return true;
    engine.capture.cancel();
    engine.reference.cancel();
    engine.inputAdjustment.state.store (InputAdjustment::idle);
    auto current = snapshot();
    if (alternate.isValid() && ! restore (alternate, true)) return false;
    alternate = current;
    bankB.store (useB);
    ++uiRevision;
    updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
    return true;
}

void AmpProcessor::copySound()
{
    const ScopedLock lock (stateLock);
    alternate = snapshot();
    updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
}

void AmpProcessor::getStateInformation (MemoryBlock& data)
{
    const ScopedLock lock (stateLock);
    auto state = snapshot();
    // Store both sounds in the DAW project, but only the audible one in a preset.
    state.setProperty ("bankB", bankB.load(), nullptr);
    state.setProperty ("editDI", editDI.load(), nullptr);
    if (alternate.isValid()) state.addChild (alternate.createCopy(), -1, nullptr);
    // The guitar jack is local to this interface, so keep it out of presets.
    if (standalone())
        state.setProperty ("inputSource", (int) getInputSource(), nullptr);
    else
        state.setProperty ("lowLatency", lowLatency(), nullptr);
    MemoryOutputStream stream (data, false);
    state.writeToStream (stream);
}

void AmpProcessor::setStateInformation (const void* data, int size)
{
    if (size <= 0 || size > maximumStateSize || data == nullptr) return;
    auto state = ValueTree::readFromData (data, (size_t) size);
    const ScopedLock lock (stateLock);
    if (! restore (state, false)) return;
    alternate = state.getChildWithName ("FjordAmp");
    bankB.store ((bool) state.getProperty ("bankB", false));
    editDI.store ((bool) state.getProperty ("editDI", false));
    // Older projects had fixed compensation. This flag belongs to the
    // insert, never to the selected preset, A/B sound or physical device.
    if (! standalone()) setLowLatency ((bool) state.getProperty ("lowLatency", false));
    if (standalone() && state.hasProperty ("inputSource"))
    {
        const int saved = state.getProperty ("inputSource", 0);
        selectInputSource ((InputSource) jlimit (0, (int) InputSource::monoSum, saved));
    }
    ++uiRevision;
}
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new fjord::AmpProcessor();
}
