#include "Amp.h"
#include "PitchBoundTest.h"
#include "AudioMemory.h"
#include "CallbackProbe.h"
#include "Spectrum.h"
#include <chrono>
#include <future>
#include <iostream>
#include <limits>
#include <numeric>
#include <stdexcept>

namespace fjord
{
struct PitchSearchTest
{
    // Independent reference: no prefix sums, candidate pruning or early exits.
    static void check()
    {
        juce::Random random (8031);
        for (int rate : { 44100, 48000, 96000, 192000 })
        {
            PitchShifter p;
            p.prepare (rate, juce::roundToInt (.0035 * rate));
            const int n = p.window;
            auto compare = [&] (int origin, int preview, bool up, int limit)
            {
                const int last = up ? std::min (limit, p.sinceAttack + p.lookahead) : limit - n;
                const float* ref = p.windowAt (std::max (n - 1, preview + origin));
                float least = std::numeric_limits<float>::max();
                int expected = n;
                for (int lag = n; lag <= last; ++lag)
                {
                    const float* other = p.windowAt (preview + lag);
                    float error = 0;
                    for (int j = 0; j < n; ++j)
                    {
                        const float d = ref[j] - other[j];
                        error += d * d;
                    }
                    if (error < least)
                    {
                        least = error;
                        expected = lag;
                    }
                }
                if (p.findSplice ((float) origin, preview, up, limit) != expected - origin)
                    throw std::runtime_error ("Pitch splice differs from exhaustive search at " + std::to_string (rate));
            };

            compare (0, p.lookahead, true, p.fastHistory); // silence
            for (int pattern = 0; pattern < 3; ++pattern)
            {
                p.reset();
                // Wrap the ring with the reference spanning the boundary.
                for (int i = 0; i < p.mask + n / 2; ++i)
                {
                    const float noise = random.nextFloat() - .5f;
                    p.store (pattern == 0 ? noise : pattern == 1 ? .2f * std::sin (.036f * i) + 1.e-5f * noise
                                                                : .1f * i / p.mask);
                }
                compare (n - p.lookahead, p.lookahead, true, p.history);
                compare (p.fastHistory - n + 1, 0, false, p.fastHistory);
                p.sinceAttack = n / 2;
                compare (0, p.lookahead, true, p.history);
            }

            // An exact periodic contour ties the seed at n+8 with n+3.
            // Even the earlier, non-grid match must win.
            p.reset();
            double sum = 0;
            for (size_t i = 0; i < p.keys.size(); ++i)
            {
                p.keys[i] = (float) (i % 5);
                if (i < p.prefix.size()) p.prefix[i] = (sum += p.keys[i]);
            }
            p.cursor = p.mask;
            compare ((n + 8) % 5, p.lookahead, true, p.fastHistory);
        }
        std::cout << "PASS Pitch splice agrees with exhaustive search, including wrap and ties\n";
    }
};
}

namespace
{
using namespace fjord;
using namespace juce;

void require (bool ok, const String& reason)
{
    if (! ok)
        throw std::runtime_error (reason.toStdString());
}

void checkSharedCalibration()
{
    // Run before any prepared plug-in so the last-owner check is meaningful.
    std::weak_ptr<const Calibration> last;
    {
        std::array<std::future<std::shared_ptr<const Calibration>>, 8> tasks;
        for (auto& task : tasks)
            task = std::async (std::launch::async, [] { return Calibration::shared (96000); });
        const auto first = tasks.front().get();
        for (size_t i = 1; i < tasks.size(); ++i)
            require (tasks[i].get() == first, "Concurrent tracks loaded duplicate banks");
        require (Calibration::shared (192000) == first, "Resampled capture was duplicated");
        require (Calibration::shared (48000) != first, "Distinct captures were aliased");
        int samples = 0;
        for (const auto& ir : first->filters) samples += ir.getNumSamples();
        require (first->rate == 96000 && samples > 0, "Missing shared impulse data");
        std::cout << "PASS Eight concurrent tracks share " << samples * sizeof (float)
                  << " bytes of 96 kHz impulse samples\n";
        last = first;
    }
    require (last.expired(), "Unused calibration retained");

    // Resetting an imported IR before prepare must not require a bank.
    auto engine = std::make_unique<AmpProcessor>();
    Samples ir (1, 8);
    ir.clear();
    ir.setSample (0, 0, 1.f);
    engine->engine.setCab (std::move (ir), 48000);
    engine->engine.useInternalCab();
    engine->prepareToPlay (48000, 64);
    require (engine->getLatencySamples() == 371, "Unprepared cabinet reset");
}

void checkRealFFT (int order, int activeSamples)
{
    // The optimised real transform must agree with JUCE's complex path at
    // every bin. Use an unaligned buffer and poison the redundant half.
    const int size = 1 << order;
    dsp::FFT fft (order);
    std::vector<dsp::Complex<float>> input ((size_t) size), expected ((size_t) size);
    std::vector<float> storage ((size_t) size * 2 + 1);
    auto* data = storage.data() + 1;
    Random random (6789);
    for (int i = 0; i < size; ++i)
    {
        data[i] = i < activeSamples ? random.nextFloat() - .5f : 0.f;
        input[(size_t) i] = { data[i], 0.f };
    }
    fft.perform (input.data(), expected.data(), false);
    fft.performRealOnlyForwardTransform (data, false);
    for (int i = 0; i < size; ++i)
    {
        const dsp::Complex<float> actual { data[2 * i], data[2 * i + 1] };
        require (std::abs (actual - expected[(size_t) i]) < 2.e-5f, "Wrong FFT bin " + String (i));
    }
    std::fill (data + size + 2, data + 2 * size, 123.f);
    fft.performRealOnlyInverseTransform (data);
    for (int i = 0; i < size; ++i)
        require (std::abs (data[i] - input[(size_t) i].real()) < 1.e-6f, "FFT round trip");
    std::cout << "PASS " << size << "-point real FFT bins and round trip on unaligned storage\n";
}

void checkAmpConvolution()
{
    // Compare the shared transform against three independent reference IRs.
    // Exercise partial partitions, ring wrap, a reset in mid-block and
    // resampling from the 96 kHz calibration bank.
    AmpConvolution shared;
    Calibration bank;
    std::array<Convolver, 3> separate;
    std::array<Samples, 3> bands;
    Samples inputBlock (2, chunkSize), expected (2, chunkSize);
    Random random (713);
    for (double rate : { 48000., 192000. })
    {
        bank.read (rate);
        dsp::ProcessSpec spec { rate, chunkSize, 2 };
        shared.prepare (bank.rate, spec, { &bank.filters[Calibration::postLow], &bank.filters[Calibration::postMid],
                                           &bank.filters[Calibration::postHigh] });
        for (size_t b = 0; b < bands.size(); ++b)
        {
            bands[b].setSize (2, chunkSize);
            bank.load (separate[b], Calibration::postLow + (int) b);
            separate[b].prepare (spec);
        }
        constexpr int sizes[] { 1, 64, 32, 127, 128, 93 };
        for (int i = 0; i < 1200; ++i)
        {
            const int count = sizes[i % std::size (sizes)];
            if (i == 903)
            {
                shared.reset();
                for (auto& effect : separate) effect.reset();
            }
            for (int ch = 0; ch < 2; ++ch)
                for (int j = 0; j < count; ++j)
                {
                    // One side drains its entire impulse and wakes mid-block.
                    // The other plays until a reset, then both start in silence.
                    const bool quiet = (ch == 0 && i >= 130 && i < 800) || (i >= 903 && i < 950);
                    inputBlock.setSample (ch, j, quiet ? 0.f : random.nextFloat() - .5f);
                }
            shared.process (inputBlock, count, 2, { &bands[0], &bands[1], &bands[2] });
            for (size_t b = 0; b < bands.size(); ++b)
            {
                const auto src = dsp::AudioBlock<const float> (inputBlock).getSubBlock (0, count);
                auto dst = dsp::AudioBlock<float> (expected).getSubBlock (0, count);
                separate[b].process (dsp::ProcessContextNonReplacing<float> (src, dst));
                for (int ch = 0; ch < 2; ++ch)
                    for (int j = 0; j < count; ++j)
                        require (std::abs (expected.getSample (ch, j) - bands[b].getSample (ch, j)) < 1.e-6f,
                                 "Shared band convolution mismatch");
            }
        }
    }
    std::cout << "PASS Shared amp transforms against independent convolvers at 48/192 kHz\n";
}

void checkAmpTailSchedule()
{
    // An independent time-domain oracle for the first and last sample of
    // delayed partitions, including the exact boundary of the ring buffer.
    constexpr int taps[] { 0, 127, 128, 383, 384, 385, 767, 768, 1152, 3071, 3072 };
    Samples impulse (1, 3073);
    impulse.clear();
    for (size_t k = 0; k < std::size (taps); ++k)
        impulse.setSample (0, taps[k], k % 2 == 0 ? .125f : -.125f);

    AmpConvolution effect;
    effect.prepare (48000., { 48000., chunkSize, 1 }, { &impulse });
    Samples audio (1, chunkSize);
    Random noise (3759);
    constexpr int irregular[] { 31, 1, 65, 127, 32, 96, 3, 64, 128 };
    for (const int fixed : { 32, 64, 0 })
    {
        effect.reset();
        std::array<float, 18000> input {};
        for (int i = 0; i < (int) input.size(); ++i)
            if (i < 5903 || i >= 10671) input[(size_t) i] = noise.nextFloat() - .5f;

        int origin = 0;
        for (int pos = 0, step = 0; pos < (int) input.size(); ++step)
        {
            if (pos == 14415)
            {
                effect.reset();
                origin = pos;
            }
            const int limit = pos < 14415 ? 14415 : (int) input.size();
            const int count = std::min (limit - pos, fixed ? fixed : irregular[(size_t) step % std::size (irregular)]);
            audio.copyFrom (0, 0, input.data() + pos, count);
            effect.process (audio, count, 1, { &audio });
            for (int i = 0; i < count; ++i)
            {
                float expected = 0;
                for (int tap : taps)
                    if (pos + i - tap >= origin)
                        expected += input[(size_t) (pos + i - tap)] * impulse.getSample (0, tap);
                require (std::abs (audio.getSample (0, i) - expected) < 1.e-6f, "Scheduled amp tail mismatch");
            }
            pos += count;
        }
    }
    std::cout << "PASS Amp tail timing at 32/64 and irregular sizes, including silence, wrap and reset\n";
}

void checkStereoAmpSplit()
{
    Calibration bank;
    bank.read (48000);
    Amplifier shared, independent;
    dsp::ProcessSpec spec { 48000., chunkSize, 2 };
    shared.prepare (bank, spec);
    independent.prepare (bank, spec, &shared);
    AmpTone tone;
    tone.prepare (spec.sampleRate);
    std::array<AmpTone::Frame, chunkSize> frames;
    std::array<float, chunkSize> gain;
    gain.fill (bank.driveGain[65]);
    Samples actual (2, chunkSize), expected (2, chunkSize);
    Random random (13241);
    for (int pass = 0; pass < 2; ++pass)
    {
        shared.reset();
        independent.reset();
        // Split once with each of the two tail spectra active.
        const int splitBlock = pass == 0 ? 180 : 183;
        // Both first samples saturate identically, but different input
        // values force the reference to run both channels from the start.
        for (int n = 0; n < 360; ++n)
        {
            const int count = n % 2 == 0 ? 73 : 64;
            if (n == 175) tone.set (.39f, .58f, .75f, .61f, false);
            for (int i = 0; i < count; ++i)
            {
                const bool initial = n == 0 && i == 0;
                const float sample = initial ? 3.f / bank.inputSaturation : random.nextFloat() * .1f - .05f;
                const float other = n == splitBlock && i == 16 ? -.25f : sample;
                actual.setSample (0, i, sample);
                actual.setSample (1, i, other);
                expected.setSample (0, i, sample);
                expected.setSample (1, i, initial ? 4.f / bank.inputSaturation : other);
            }
            const auto block = tone.render (frames.data(), count);
            shared.process (actual, count, bank, gain.data(), 2, tone, block);
            independent.process (expected, count, bank, gain.data(), 2, tone, block);
            for (int ch = 0; ch < 2; ++ch)
                require (std::equal (actual.getReadPointer (ch), actual.getReadPointer (ch) + count,
                                     expected.getReadPointer (ch)), "Amp history or linked detector changed on split");
        }
    }
    std::cout << "PASS Identical stereo amp input splitting during a tone sweep\n";
}

void checkAudio (AmpProcessor& plugin, Samples& block)
{
    MidiBuffer midi;
    plugin.processBlock (block, midi);
    for (int ch = 0; ch < block.getNumChannels(); ++ch)
        for (int i = 0; i < block.getNumSamples(); ++i)
            require (std::isfinite (block.getSample (ch, i)), "Nonfinite output");
}

void feedTone (AmpProcessor& plugin, int seconds, float amplitude, double frequency)
{
    const auto sr = 48000;
    Samples block (2, 500);
    for (int i = 0; i < sr * seconds; i += block.getNumSamples())
    {
        for (int j = 0; j < block.getNumSamples(); ++j)
        {
            const auto phase = MathConstants<double>::twoPi * (i + j) * frequency / sr;
            block.setSample (0, j, amplitude * (float) std::sin (phase));
            block.setSample (1, j, 0);
        }
        checkAudio (plugin, block);
    }
}

void checkAnalysis (AmpProcessor& plugin)
{
    plugin.prepareToPlay (48000, 512);
    auto& engine = plugin.engine;
    auto& trim = engine.inputAdjustment;
    trim.state.store (InputAdjustment::start);
    engine.meters.tuner.store (true);
    plugin.learnTone();
    feedTone (plugin, 5, .125f, 110);
    require (trim.state.load() == InputAdjustment::ready, "DI measurement not ready");
    require (std::abs (trim.adjustedDb.load() - 6.0618f) < .01f, "Wrong input gain");
    require (std::abs (engine.meters.tuningHz.load() - 110.f) < .1f, "Tuner outside tolerance");
    require (engine.capture.readProfile().enabled && engine.capture.progress.load() == 0, "Missing match");
    for (float value : engine.capture.readProfile().curve)
        require (std::isfinite (value) && std::abs (value) <= 12, "Invalid correction");
    trim.state.store (InputAdjustment::start);
    feedTone (plugin, 3, 0, 110);
    require (trim.state.load() == InputAdjustment::tooQuiet, "Silence would trigger a gain change");
    require (engine.meters.tuningHz.load() == 0, "Tuner stuck on last note");
    engine.meters.tuner.store (false);
    Samples fullScale (2, 512);
    fullScale.clear();
    fullScale.setSample (0, 42, -1.f);
    trim.state.store (InputAdjustment::start);
    plugin.setValue (input, .25f);
    checkAudio (plugin, fullScale);
    require (engine.meters.rawInputAtLimit.load(), "Digital trim hid an overloaded source");
    feedTone (plugin, 3, .2f, 110);
    require (trim.state.load() == InputAdjustment::atLimit, "Input overload during calibration");
    plugin.setValue (input, .5f);
    std::cout << "PASS Input adjustment, silence and full-scale detection, tuner, DI learning\n";
}

void writeImpulse (const File& file, bool stereoIR = false)
{
    const int channels = stereoIR ? 2 : 1;
    MemoryOutputStream stream;
    stream.write ("RIFF", 4);
    stream.writeInt (36 + 128 * channels);
    stream.write ("WAVEfmt ", 8);
    stream.writeInt (16);
    stream.writeShort (1);
    stream.writeShort ((short) channels);
    stream.writeInt (48000);
    stream.writeInt (96000 * channels);
    stream.writeShort ((short) (2 * channels));
    stream.writeShort (16);
    stream.write ("data", 4);
    stream.writeInt (128 * channels);
    for (int i = 0; i < 64; ++i)
    {
        const short sample = i == 0 ? 15000 : i == 17 ? -4800 : 0;
        stream.writeShort (sample);
        if (stereoIR) stream.writeShort ((short) -sample);
    }
    require (file.replaceWithData (stream.getData(), stream.getDataSize()), "WAV write failed");
}

void checkWarmBand()
{
    auto plugin = std::make_unique<AmpProcessor>();
    auto& p = *plugin;
    for (int id : { shapeOn, pitchOn, ampOn, cabOn }) p.setValue (id, 0);
    p.setValue (warmA, normalise (warmA, 400));
    p.setValue (warmB, normalise (warmB, 1600));
    for (int sr : { 44100, 48000, 96000 })
    {
        p.prepareToPlay (sr, 64);
        const int delay = p.getLatencySamples();
        auto render = [&] (int hz, float d, bool enabled)
        {
            p.setValue (warmOn, enabled ? 1.f : 0.f);
            p.setValue (warmDepth, d);
            p.reset();
            Samples audio (2, sr / 2);
            audio.clear();
            for (int i = 0; i < audio.getNumSamples(); ++i)
                audio.setSample (0, i, .18f * (float) std::sin (MathConstants<double>::twoPi * hz * i / sr));
            checkAudio (p, audio);
            require (audio.getMagnitude (1, 0, audio.getNumSamples()) == 0, "WARM leaked into right channel");
            require (p.getLatencySamples() == delay, "WARM changed latency");
            return audio;
        };
        auto compare = [&] (int hz, float d)
        {
            auto dry = render (hz, d, false), wet = render (hz, d, true);
            const int n = sr / 4;
            const float level = dry.getRMSLevel (0, n, n);
            require (level > .01f, "Missing WARM test tone");
            const float gain = Decibels::gainToDecibels (wet.getRMSLevel (0, n, n) / level);
            wet.addFrom (0, 0, dry, 0, 0, 2 * n, -1);
            const float residual = wet.getRMSLevel (0, n, n) / level;
            if (d == 0) require (wet.getMagnitude (0, 2 * n) == 0, "Zero depth coloured WORM");
            if (hz == 800 && d == 1)
                std::cout << "WARM " << sr << " Hz level delta " << gain << " dB, residual " << residual << '\n';
            require (std::abs (gain) < 1.f, "WARM uncompensated level");
            return residual;
        };
        compare (800, 0);
        const auto mild = compare (800, .4f), hot = compare (800, 1);
        require (mild > .005f && hot > 2 * mild, "WARM depth did not increase colour");
        require (compare (40, 1) < hot * .05f && compare (12000, 1) < hot * .05f, "WARM out-of-band distortion");
        auto tone = render (800, 1, true);
        for (int h : { 2, 3 })
        {
            double x = 0, y = 0;
            for (int i = sr / 4; i < sr / 2; ++i)
            {
                const double phase = MathConstants<double>::twoPi * h * 800 * i / sr;
                x += tone.getSample (0, i) * std::cos (phase);
                y += tone.getSample (0, i) * std::sin (phase);
            }
            require (std::hypot (x, y) * 8 / sr > .001, "WARM harmonic missing");
        }
    }
    // Change both edges during a sustained signal. Include reversed and
    // coincident endpoints, odd block sizes, bypass and a mono output.
    auto layout = p.getBusesLayout();
    layout.getChannelSet (true, 0) = layout.getChannelSet (false, 0) = AudioChannelSet::mono();
    require (p.setBusesLayout (layout), "WARM mono layout");
    p.prepareToPlay (48000, 63);
    Samples block (1, 63);
    float previousSample = 0;
    for (int b = 0; b < 420; ++b)
    {
        if (b % 33 == 0)
        {
            p.setValue (warmA, (b / 33) % 2 ? .95f : .02f);
            p.setValue (warmB, (b / 33) % 3 ? .02f : .95f);
        }
        p.setValue (warmOn, b % 85 < 60 ? 1.f : 0.f);
        for (int i = 0; i < 63; ++i)
            block.setSample (0, i, .15f * (float) std::sin ((b * 63 + i) * .07));
        checkAudio (p, block);
        for (int i = 0; i < 63; ++i)
        {
            const auto x = block.getSample (0, i);
            require (std::abs (x) < .6f && std::abs (x - previousSample) < .12f, "WARM automation spike");
            previousSample = x;
        }
    }
    p.setValue (warmOn, 1);
    p.setValue (voiceMode, 1);
    p.restoreDefaults();
    require (p.params[warmOn]->getValue() == 1, "SHEEP reset touched WARM");
    auto sheep = [&] (float enabled)
    {
        p.setValue (warmOn, enabled);
        p.reset();
        Samples signal (1, 4096);
        for (int i = 0; i < 4096; ++i) signal.setSample (0, i, .1f * (float) std::sin (i * .09));
        checkAudio (p, signal);
        return signal;
    };
    const auto plain = sheep (0);
    auto coloured = sheep (1);
    coloured.addFrom (0, 0, plain, 0, 0, 4096, -1);
    require (coloured.getMagnitude (0, 4096) == 0, "WARM changed SHEEP");
    p.setValue (voiceMode, 0);
    p.restoreDefaults();
    require (p.params[warmOn]->getValue() == 0, "WORM reset left WARM enabled");
    std::cout << "PASS WARM band isolation, harmonics, depth, level, delay and independent resets\n";
}

void checkState (AmpProcessor& plugin)
{
    TemporaryFile cabFile (".wav"), presetFile (".fjord");
    writeImpulse (cabFile.getFile());
    require (plugin.loadCab (cabFile.getFile()), "WAV import");
    plugin.setValue (drive, .73f);
    plugin.setValue (warmOn, 1);
    plugin.setValue (warmA, .26f);
    plugin.setValue (warmB, .53f);
    plugin.setValue (warmDepth, .78f);
    plugin.setValue (doubleOn, 1);
    plugin.setValue (spread, 1);
    const auto curve = plugin.engine.capture.readProfile().curve;
    const auto label = plugin.cabName();
    MemoryBlock state;
    plugin.getStateInformation (state);
    require (plugin.savePreset (presetFile.getFile()), "Preset save failed");
    require (cabFile.getFile().deleteFile(), "Could not remove test WAV");
    auto verify = [&]()
    {
        require (plugin.params[warmOn]->getValue() == 1 && plugin.params[warmA]->getValue() == .26f
                 && plugin.params[warmB]->getValue() == .53f && plugin.params[warmDepth]->getValue() == .78f,
                 "WARM settings lost");
        require (plugin.cabName() == label, "Embedded WAV missing");
        require (plugin.engine.capture.readProfile().enabled && plugin.engine.capture.readProfile().curve == curve, "Tone lost");
        require (plugin.params[drive]->getValue() == .73f, "Parameter lost");
        require (plugin.params[doubleOn]->getValue() == 1 && plugin.params[spread]->getValue() == 1,
                 "Double settings lost");
    };
    plugin.restoreDefaults();
    require (! plugin.engine.capture.readProfile().enabled && plugin.cabName().isEmpty(), "Reset failed");
    require (plugin.openPreset (presetFile.getFile()), "Preset reload");
    verify();
    plugin.restoreDefaults();
    plugin.setStateInformation (state.getData(), (int) state.getSize());
    verify();
    require (! plugin.usingB() && plugin.switchSound (true), "Initial B recall");
    verify();
    plugin.setValue (drive, .24f);
    plugin.setValue (warmOn, 0);
    plugin.setValue (doubleOn, 0);
    plugin.setValue (spread, 0);
    plugin.resetCab();
    plugin.clearTone();
    require (plugin.switchSound (false), "Return to A");
    verify();
    MemoryBlock both;
    plugin.getStateInformation (both);
    auto restored = std::make_unique<AmpProcessor>();
    restored->setStateInformation (both.getData(), (int) both.getSize());
    require (restored->cabName() == label && restored->switchSound (true), "Restore two sounds");
    require (restored->usingB() && restored->params[warmOn]->getValue() == 0 && restored->cabName().isEmpty() && ! restored->engine.capture.readProfile().enabled
             && restored->params[drive]->getValue() == .24f && restored->params[doubleOn]->getValue() == 0
             && restored->params[spread]->getValue() == 0, "B leaked or lost its settings");
    restored->copySound();
    require (restored->switchSound (false) && restored->params[drive]->getValue() == .24f, "Copy B to A");
    restored->setValue (drive, .64f);
    restored->copySound();
    require (restored->switchSound (true) && restored->params[drive]->getValue() == .64f, "Copy A to B");
    std::cout << "PASS A/B recall, independent cabinets, both copy directions and project restore\n";
    auto legacy = ValueTree::readFromData (state.getData(), state.getSize());
    for (int i = warmOn; i < controlCount; ++i) legacy.removeProperty (controls[(size_t) i].id, nullptr);
    MemoryOutputStream oldState;
    legacy.writeToStream (oldState);
    plugin.setStateInformation (oldState.getData(), (int) oldState.getDataSize());
    require (plugin.params[warmOn]->getValue() == 0, "Old project inherited WARM");
    legacy.setProperty ("version", 1, nullptr);
    for (const float ms : { 0.f, 1.f, 8.f, 9.f, 12.f, 18.f, 19.f, 30.f })
    {
        legacy.setProperty ("double_spread", ms / 30.f, nullptr);
        MemoryOutputStream data;
        legacy.writeToStream (data);
        plugin.setStateInformation (data.getData(), (int) data.getDataSize());
        require (plugin.params[doubleOn]->getValue() == (float) (ms > 0), "Legacy Double enable");
        if (ms > 0)
            require (physical (spread, plugin.params[spread]->getValue()) == (ms < 9 ? 6 : ms > 18 ? 24 : 12),
                     "Wrong legacy spacing at " + String (ms) + "ms");
    }
    legacy.removeProperty ("double_on", nullptr);
    legacy.removeProperty ("double_spread", nullptr);
    MemoryOutputStream legacyData;
    legacy.writeToStream (legacyData);
    plugin.setStateInformation (legacyData.getData(), (int) legacyData.getDataSize());
    require (plugin.params[doubleOn]->getValue() == 0 && physical (spread, plugin.params[spread]->getValue()) == 12,
             "An old project inherited doubling");
    plugin.setValue (shapeOn, 0);
    plugin.setValue (matchOn, 0);
    plugin.setValue (ampOn, 0);
    plugin.prepareToPlay (48000, 512);
    Samples audio (2, 512);
    audio.clear();
    audio.setSample (0, 0, 1);
    checkAudio (plugin, audio);
    const int delay = plugin.getLatencySamples();
    require (audio.getSample (0, delay) > .01f, "Cab response missing");
    const auto ratio = audio.getSample (0, delay + 17) / audio.getSample (0, delay);
    require (std::abs (ratio + .32f) < .0001f, "Stored cab impulse response changed");
    std::cout << "PASS Preset, host state, learned curve, embedded WAV after source removal\n";
}

void checkFactoryPresets (const File& folder)
{
    auto files = folder.findChildFiles (File::findFiles, true, "*.worm;*.blessed");
    require (files.size() >= 6, "Incomplete Blessed preset library");
    for (const auto& file : files)
    {
        Settings expected {};
        for (auto wrapper : { AudioProcessor::wrapperType_Standalone, AudioProcessor::wrapperType_VST3,
                              AudioProcessor::wrapperType_AudioUnit })
        {
            AudioProcessor::setTypeOfNextNewPlugin (wrapper);
            auto app = std::make_unique<AmpProcessor>();
            AudioProcessor::setTypeOfNextNewPlugin (AudioProcessor::wrapperType_Undefined);
            require (app->openPreset (file), "Cannot read " + file.getFileName());
            if (wrapper == AudioProcessor::wrapperType_Standalone)
                expected = app->parameterValues();
            else
                require (app->parameterValues() == expected, "Inconsistent preset " + file.getFileName());
        }
    }
    std::cout << "PASS " << files.size() << " factory presets across standalone, VST3 and AU processor modes\n";
}

void checkLocalPresets (AmpProcessor& plugin)
{
    auto folder = File::getSpecialLocation (File::commonApplicationDataDirectory)
        .getChildFile ("Odeholm Audio/thall amp");
    const auto presets = folder.getChildFile ("Presets/Factory").findChildFiles (File::findFiles, true, "*.afx");
    const auto tones = folder.getChildFile ("Tone Match Presets").findChildFiles (File::findFiles, true, "*.odtp");
    if (presets.isEmpty() && tones.isEmpty())
    {
        std::cout << "SKIP Optional local library absent\n";
        return;
    }
    Samples probe (2, 8192);
    juce::Random random (483);
    for (int i = 0; i < probe.getNumSamples(); ++i)
    {
        const auto x = .18f * std::sin (.012f * i) + .08f * (random.nextFloat() - .5f);
        probe.setSample (0, i, x);
        probe.setSample (1, i, x);
    }
    auto play = [&]
    {
        plugin.reset();
        Samples audio (probe);
        checkAudio (plugin, audio);
        return audio;
    };
    for (const auto& file : presets)
    {
        require (plugin.openPreset (file), file.getFileName());
        for (auto* param : plugin.params)
            require (param->getValue() >= 0 && param->getValue() <= 1, "Invalid preset value");
        require (play().getMagnitude (4096, 4096) > 1.e-6f, "Silent preset " + file.getFileName());
    }
    plugin.restoreDefaults();
    plugin.setValue (amount, 1.f);
    auto flat = play();
    for (const auto& file : tones)
    {
        require (plugin.loadTone (file), file.getFileName());
        require (plugin.engine.capture.readProfile().enabled, "Inactive imported tone");
        auto processed = play();
        processed.addFrom (0, 0, flat, 0, 0, 8192, -1.f);
        require (processed.getMagnitude (0, 4096, 4096) > .0001f, "Ineffective imported tone " + file.getFileName());
    }
    std::cout << "PASS Rendered " << presets.size() << " local presets and " << tones.size() << " tone profiles\n";
}

void checkDeviceMemory()
{
    TemporaryFile file (".settings");
    PropertiesFile::Options options;
    options.applicationName = "Blessed";
    AudioMemory::Setup live;
    live.inputDeviceName = live.outputDeviceName = "Interface A";
    live.sampleRate = 48000;
    live.bufferSize = 64;
    live.inputChannels.setRange (2, 2, true);
    live.outputChannels.setRange (0, 2, true);
    {
        PropertiesFile saved (file.getFile(), options);
        auto legacy = parseXML ("<DEVICESETUP deviceType=\"ASIO\" audioDeviceName=\"Interface A\""
                                " audioDeviceBufferSize=\"256\"><MIDIINPUT name=\"Footswitch\"/></DEVICESETUP>");
        saved.setValue ("audioSetup", legacy.get());
        require (AudioMemory::store (saved, "ASIO", live, std::move (legacy), true) && saved.saveIfNeeded(),
                 "Could not migrate device preferences");
    }
    PropertiesFile reopened (file.getFile(), options);
    auto saved = reopened.getXmlValue ("audioSetup");
    require (saved && AudioMemory::sameDevice (*saved, "ASIO", live)
             && saved->getDoubleAttribute ("audioDeviceRate") == 48000
             && saved->getIntAttribute ("audioDeviceBufferSize") == 64
             && saved->getStringAttribute ("audioDeviceInChans") == "1100"
             && saved->getStringAttribute ("audioDeviceOutChans") == "11"
             && saved->getChildByName ("MIDIINPUT") != nullptr, "ASIO channel or buffer recall");
    const auto previous = reopened.getValue ("audioSetup");
    live.inputDeviceName = live.outputDeviceName = "Interface B";
    require (! AudioMemory::store (reopened, "Windows Audio", live, nullptr, true)
             && ! AudioMemory::store (reopened, "ASIO", live, std::move (saved), false)
             && reopened.getValue ("audioSetup") == previous, "Fallback replaced the selected interface");
    auto changed = parseXML ("<DEVICESETUP deviceType=\"ASIO\" audioDeviceName=\"Interface B\"/>");
    require (AudioMemory::store (reopened, "ASIO", live, std::move (changed), false)
             && AudioMemory::sameDevice (*reopened.getXmlValue ("audioSetup"), "ASIO", live),
             "An explicit change could not replace the previous interface");
    std::cout << "PASS Standalone settings migration, channel masks, fallback and explicit device change\n";
}

void checkMonitoring()
{
    AudioProcessor::setTypeOfNextNewPlugin (AudioProcessor::wrapperType_Standalone);
    auto app = std::make_unique<AmpProcessor>();
    AudioProcessor::setTypeOfNextNewPlugin (AudioProcessor::wrapperType_Undefined);
    require (app->lowLatency(), "Standalone monitoring should default to Low Latency");
    auto& p = *app;
    for (int rate : { 44100, 48000, 96000 })
        for (int frames : { 32, 64, 128, 257 })
        {
            const int live = roundToInt (.001 * rate) + 11;
            const int full = 11 + roundToInt (.0075 * rate);
            p.prepareToPlay (rate, frames);
            Samples block (2, frames);
            auto impulse = [&] (bool enabled, bool dry)
            {
                p.setLowLatency (enabled);
                p.setValue (power, dry ? 0.f : 1.f);
                p.reset();
                std::vector<float> out;
                while ((int) out.size() < full + 2048)
                {
                    block.clear();
                    if (out.empty()) block.setSample (0, 0, .5f);
                    checkAudio (p, block);
                    auto* data = block.getReadPointer (0);
                    out.insert (out.end(), data, data + frames);
                }
                require (p.engine.monitoringLatency() == (enabled ? live : full), "Monitoring latency readout");
                return out;
            };
            auto dry = impulse (true, true);
            for (int i = 0; i < (int) dry.size(); ++i)
                require (dry[(size_t) i] == (i == live ? .5f : 0.f), "Live bypass timing");
            p.setValue (shapeOn, 0);
            auto ref = impulse (false, false);
            auto wet = impulse (true, false);
            auto onset = [] (const std::vector<float>& audio)
            {
                float peak = 0;
                for (auto x : audio) peak = std::max (peak, std::abs (x));
                require (peak > .001f, "Silent monitoring path");
                return (int) (std::find_if (audio.begin(), audio.end(),
                        [peak] (float x) { return std::abs (x) > .01f * peak; }) - audio.begin());
            };
            require (onset (ref) - onset (wet) == full - live, "WORM wet signal wasn't advanced");
            // Moving the impulse within an FFT block changes rounding.
            // Measure error energy relative to the full impulse response.
            double error = 0, energy = 0, peakError = 0;
            for (int i = 0; i < 2048; ++i)
            {
                const double sample = ref[(size_t) (i + full - live)];
                const double delta = wet[(size_t) i] - sample;
                error += delta * delta;
                energy += sample * sample;
                peakError = std::max (peakError, std::abs (delta));
            }
            const double residual = std::sqrt (error / energy);
            std::cout << "Residual " << residual << " peak " << peakError << "  ";
            require (residual < .0001 && peakError < .00003, "Amp or cabinet changed during latency alignment");
            std::cout << "Monitor " << rate << " Hz / " << frames << " frames, WORM onset "
                      << onset (ref) << " -> " << onset (wet) << ", bypass " << live << "\n";
        }

    p.restoreDefaults();
    p.prepareToPlay (48000, 64);
    Samples block (2, 64);
    auto checkTime = [&] (int expected)
    {
        block.clear();
        checkAudio (p, block);
        require (p.engine.monitoringLatency() == expected, "Incorrect automatic pitch lookahead");
    };
    checkTime (59);
    p.setValue (whammy, normalise (whammy, -5));
    checkTime (59);
    p.setValue (pitchOn, 0);
    checkTime (59);
    p.setValue (pitchOn, 1);
    p.setValue (whammy, normalise (whammy, 12));
    checkTime (190);
    p.setValue (voiceMode, 1);
    checkTime (59);
    p.setValue (voiceMode, 0);
    p.setValue (whammy, .5f);
    p.setValue (thicken, .2f);
    checkTime (59);
    p.restoreDefaults();
    checkTime (59);

    // The physical DI must arrive on the same sample for both models, even
    // when WORM has a non-zero shift stored behind SHEEP.
    p.setValue (whammy, normalise (whammy, 12));
    p.setValue (voiceMode, 1);
    for (int id : { modelOn, compOn, chorusOn, sheepDouble, verbOn }) p.setValue (id, 0);
    p.reset();
    block.clear();
    block.setSample (0, 0, .25f);
    checkAudio (p, block);
    require (block.getSample (0, 59) == .25f, "SHEEP short path timing");
    p.setValue (voiceMode, 0);
    p.restoreDefaults();

    p.setLowLatency (false);
    // Compare against the unchanged plug-in path, including pitch splices
    // after the history ring has wrapped.
    auto host = std::make_unique<AmpProcessor>();
    auto layout = host->getBusesLayout();
    layout.getChannelSet (true, 0) = AudioChannelSet::mono();
    require (host->setBusesLayout (layout), "Monitoring reference layout");
    for (float interval : { -5.f, 7.f, 0.f })
    {
        for (auto* processor : { &p, host.get() })
        {
            processor->restoreDefaults();
            processor->setValue (whammy, normalise (whammy, interval));
            if (interval == 0) processor->setValue (thicken, .4f);
            processor->prepareToPlay (48000, 64);
        }
        require (p.getLatencySamples() == 371 && host->getLatencySamples() == 371, "Pitch timing");
        for (int b = 0; b < 240; ++b)
        {
            for (int i = 0; i < 64; ++i)
                block.setSample (0, i, .15f * std::sin (.029f * (b * 64 + i)));
            Samples reference (block);
            checkAudio (p, block);
            checkAudio (*host, reference);
            for (int i = 0; i < 64; ++i)
                require (std::abs (block.getSample (0, i) - reference.getSample (0, i)) < 1.e-5f,
                         "Standalone shift changed the sound");
        }
    }
    p.restoreDefaults();

    p.setLowLatency (true);
    // A held note exercises all read taps and reversals before a fade ends.
    for (int id : { shapeOn, ampOn, cabOn }) p.setValue (id, 0);
    p.reset();
    float last = 0, worst = 0;
    for (int b = 0; b < 320; ++b)
    {
        if (b == 32 || b == 45) p.setLowLatency (false);
        if (b == 35 || b == 60) p.setLowLatency (true);
        if (b == 80 || b == 160) p.setValue (whammy, normalise (whammy, 7.f));
        if (b == 120 || b == 200) p.setValue (whammy, normalise (whammy, -5.f));
        if (b == 100 || b == 140 || b == 180 || b == 220) p.setValue (whammy, .5f);
        if (b == 240 || b == 280) p.setValue (thicken, .4f);
        if (b == 300 || b == 307) p.setValue (whammy, normalise (whammy, 7.f));
        if (b == 304 || b == 315) p.setValue (whammy, normalise (whammy, -5.f));
        if (b == 260 || b == 300) p.setValue (thicken, 0);
        for (int i = 0; i < 64; ++i)
            block.setSample (0, i, .15f * std::sin (.029f * (b * 64 + i)));
        checkAudio (p, block);
        for (int i = 0; i < 64; ++i)
        {
            const float x = block.getSample (0, i);
            worst = std::max (worst, std::abs (x - last));
            last = x;
        }
    }
    require (worst > .001f && worst < .02f, "Click on monitoring transition");
    std::cout << "PASS Standalone latency, pitch monitoring and tap changes, max step " << worst << "\n";
}

void checkLivePitch()
{
    AudioProcessor::setTypeOfNextNewPlugin (AudioProcessor::wrapperType_Standalone);
    auto p = std::make_unique<AmpProcessor>();
    AudioProcessor::setTypeOfNextNewPlugin (AudioProcessor::wrapperType_Undefined);
    for (int id : { shapeOn, ampOn, cabOn, matchOn }) p->setValue (id, 0);
    const double tau = MathConstants<double>::twoPi;
    for (int rate : { 44100, 48000, 96000 })
    {
        const int frames = rate == 44100 ? 32 : rate == 48000 ? 64 : 257;
        Samples audio (2, frames);
        for (int shift : { -24, -12, -5, 0, 2, 7, 12, 24 })
        {
            // Zero tests the isolated octave, not a mix dominated by dry DI.
            p->setValue (whammy, normalise (whammy, (float) shift));
            p->setValue (thicken, shift == 0 ? 1.f : 0.f);
            p->setValue (latency, shift == -12 || shift == 12 ? 1.f : 0.f);
            p->prepareToPlay (rate, frames);
            const int expected = shift > 0 ? 22 + roundToInt (.0035 * rate) : 11 + roundToInt (.001 * rate);
            require (p->getLatencySamples() == expected, "Live pitch compensation");
            const int rest = rate / 7 + 17;
            const int length = rest + rate / 2;
            Random random (6172);
            std::vector<float> out;
            for (int start = 0; start < length; start += frames)
            {
                audio.clear();
                for (int i = 0; i < frames; ++i)
                {
                    const double t = (double) (start + i - rest) / rate;
                    const auto x = t < 0 ? .0007 * (random.nextFloat() - .5f) : .15 * std::sin (tau * 220 * t);
                    audio.setSample (0, i, (float) x);
                }
                checkAudio (*p, audio);
                const float* samples = audio.getReadPointer (0);
                out.insert (out.end(), samples, samples + frames);
            }
            auto begin = out.begin() + rest;
            const auto onset = std::find_if (begin, out.end(), [] (float x) { return std::abs (x) > .003f; }) - begin;
            require (onset > 0 && onset < expected + rate / 500, "Delayed live pick at " + String (shift));

            // Measure the shifted tone itself after multiple ring wraps.
            // Time between first and last rising zero crossings avoids
            // rounding the result to an integer number of cycles.
            int first = -1, last = 0, cycles = 0;
            float step = 0;
            for (int i = rest + rate / 10; i < length; ++i)
            {
                const float x = out[(size_t) i], prev = out[(size_t) i - 1];
                step = std::max (step, std::abs (x - prev));
                if (prev < 0 && x >= 0)
                {
                    if (first < 0) first = i;
                    else ++cycles;
                    last = i;
                }
            }
            const double hz = 220 * std::exp2 ((shift == 0 ? -12 : shift) / 12.);
            require (cycles > 10 && std::abs (cycles * (double) rate / (last - first) / hz - 1) < .003,
                     "Pitch drift at " + String (shift) + " semitones, " + String (rate) + " Hz");
            require (step < .04f, "Discontinuity in held pitch");
        }
    }

    // Repeated damped notes, low pickup noise and irregular block phase.
    // A shifter that free-runs through the gaps can miss the next pick.
    p->setValue (latency, 0);
    constexpr int spacing = 7543;
    for (int shift : { -5, 7, 24 })
    {
        p->setValue (whammy, normalise (whammy, (float) shift));
        p->prepareToPlay (48000, 64);
        Random random (6172);
        Samples block (2, 64);
        int hits = 0;
        bool found = false;
        for (int start = 0; start < spacing * 9; start += 64)
        {
            block.clear();
            for (int i = 0; i < 64; ++i)
            {
                const int sample = (start + i) % spacing;
                const double t = sample / 48000.;
                double x = (random.nextFloat() - .5) * .0007;
                if (start + i >= spacing && sample < 4800)
                    x += std::min (1., (4800 - sample) / 180.) * std::exp (-19 * t)
                       * (.15 * std::sin (tau * 110 * t) + .062 * std::sin (tau * 330 * t)
                          + .035 * std::sin (tau * 990 * t) + .04 * std::cos (tau * 2310 * t) * std::exp (-500 * t));
                block.setSample (0, i, (float) x);
            }
            checkAudio (*p, block);
            for (int i = 0; i < 64 && start + i < 9 * spacing; ++i)
            {
                const int sample = (start + i) % spacing;
                if (sample == 0) found = false;
                if (! found && std::abs (block.getSample (0, i)) > .01f)
                {
                    require (sample > 40 && sample < (shift == 7 ? 180 : 110), "Missed or smeared pick after rest");
                    ++hits;
                    found = true;
                }
            }
        }
        require (hits == 8, "Missing live pitch attack");
    }
    std::cout << "PASS Live pitch timing, tuning, sustained splices and damped picks with noise\n";
}

void checkGuitarInputs()
{
    using Source = AmpProcessor::InputSource;
    AudioProcessor::setTypeOfNextNewPlugin (AudioProcessor::wrapperType_Standalone);
    auto app = std::make_unique<AmpProcessor>();
    AudioProcessor::setTypeOfNextNewPlugin (AudioProcessor::wrapperType_Undefined);
    require (app->standalone() && app->getInputSource() == Source::mono1, "Standalone guitar default");
    // Compare the original timing against a hosted processor below.
    app->setLowLatency (false);
    app->prepareToPlay (48000, 512);
    Samples audio (2, 512);
    auto checkRouting = [&] (float in1, float in2, float left, float right)
    {
        app->reset();
        audio.clear();
        audio.setSample (0, 0, in1);
        audio.setSample (1, 0, in2);
        app->setValue (power, 0);
        checkAudio (*app, audio);
        for (int i = 0; i < audio.getNumSamples(); ++i)
        {
            const bool peak = i == app->getLatencySamples();
            require (audio.getSample (0, i) == (peak ? left : 0), "Wrong left output");
            require (audio.getSample (1, i) == (peak ? right : 0), "Wrong right output");
        }
    };
    checkRouting (.125f, 0, .125f, .125f);
    checkRouting (.125f, -.5f, .125f, .125f);
    app->selectInputSource (Source::mono2);
    checkRouting (0, -.25f, -.25f, -.25f);
    checkRouting (.5f, -.25f, -.25f, -.25f);
    app->restoreDefaults();
    require (app->getInputSource() == Source::mono2, "Reset changed the guitar jack");
    MemoryBlock state;
    app->getStateInformation (state);
    app->selectInputSource (Source::stereoPair);
    checkRouting (.125f, -.5f, .125f, -.5f);
    app->setStateInformation (state.getData(), (int) state.getSize());
    require (app->getInputSource() == Source::mono2, "Guitar input missing after restart");

    app->setValue (stereo, 0);
    app->setValue (power, 1);
    app->reset();
    for (auto& level : app->engine.meters.in) level.store (0);
    audio.clear();
    audio.setSample (0, 0, .75f);
    audio.setSample (1, 0, .125f);
    checkAudio (*app, audio);
    require (audio.getMagnitude (0, 512) > .0001f, "Guitar muted in amp");
    require (app->engine.meters.in[1].load() == .125f, "Mono signal gained 6 dB");
    for (int i = 0; i < 512; ++i)
        require (audio.getSample (0, i) == audio.getSample (1, i), "Guitar panned to one ear");
    // Expanding a mono guitar to both speakers must not count it twice
    // in the amp's stereo-linked power detector.
    auto native = std::make_unique<AmpProcessor>();
    auto monoLayout = native->getBusesLayout();
    monoLayout.getChannelSet (true, 0) = AudioChannelSet::mono();
    monoLayout.getChannelSet (false, 0) = AudioChannelSet::mono();
    require (native->setBusesLayout (monoLayout), "Native mono comparison");
    native->prepareToPlay (48000, 512);
    Samples guitar (1, 512);
    guitar.clear();
    guitar.setSample (0, 0, .125f);
    checkAudio (*native, guitar);
    for (int i = 0; i < 512; ++i)
        require (std::abs (audio.getSample (0, i) - guitar.getSample (0, i)) < 1.e-5f,
                 "Standalone preamp and native mono bus differ");

    // Re-selecting the active cab during a note must preserve its impulse tail.
    for (int block = 0; block < 24; ++block)
    {
        if (block % 6 == 0) app->resetCab();
        for (int i = 0; i < 512; ++i)
        {
            const float sample = .1f * std::sin (.035f * (float) (512 * block + i));
            audio.setSample (0, i, -.5f);
            audio.setSample (1, i, sample);
            guitar.setSample (0, i, sample);
        }
        checkAudio (*app, audio);
        checkAudio (*native, guitar);
        for (int i = 0; i < 512; ++i)
            require (std::abs (audio.getSample (0, i) - guitar.getSample (0, i)) < 1.e-5f,
                     "Re-selecting the active cabinet changed the mono output");
    }

    auto layout = app->getBusesLayout();
    layout.getChannelSet (true, 0) = AudioChannelSet::mono();
    require (app->setBusesLayout (layout), "1-in/2-out layout");
    app->prepareToPlay (48000, 512);
    require (app->hasSingleInput(), "Mono interface not recognised");
    checkRouting (.25f, -.75f, .25f, .25f);
    TemporaryFile stereoFile (".wav");
    writeImpulse (stereoFile.getFile(), true);
    require (app->loadCab (stereoFile.getFile()), "Stereo IR import");
    app->setValue (power, 1);
    app->setValue (parallel, 1);
    app->setValue (thicken, .32f);
    app->prepareToPlay (48000, 512);
    for (int block = 0; block < 12; ++block)
    {
        audio.clear();
        for (int i = 0; i < 512; ++i)
            audio.setSample (0, i, .1f * std::sin (.035f * (float) (512 * block + i)));
        checkAudio (*app, audio);
        for (int i = 0; i < 512; ++i)
            require (std::abs (audio.getSample (0, i) + audio.getSample (1, i)) < 1.e-6f,
                     "Stereo IR collapsed after mono amp");
    }
    require (audio.getMagnitude (0, 512) > .001f, "Silent stereo IR");
    app->restoreDefaults();
    app->setValue (power, 0);
    layout.getChannelSet (false, 0) = AudioChannelSet::mono();
    require (app->setBusesLayout (layout), "1-in/1-out layout");
    app->prepareToPlay (48000, 512);
    Samples one (1, 512);
    one.clear();
    one.setSample (0, 0, .125f);
    checkAudio (*app, one);
    require (one.getSample (0, app->getLatencySamples()) == .125f, "Mono device gain");
    std::cout << "PASS Mono 1, mono 2, jack isolation, stereo, wet centring, restart, 1-in/2-out, 1-in/1-out\n";
}

void checkCabinetTail()
{
    // Compare the actual WORM cabinet with a uniform reference driven by
    // the same pre-cab signal. The sparse stereo tail spans many partitions.
    constexpr double rate = 96000;
    Samples ir (2, 65536);
    ir.clear();
    for (int tap : { 0, 63, 64, 511, 512, 513, 1023, 8191, 65535 })
    {
        ir.setSample (0, tap, .25f);
        ir.setSample (1, tap, tap == 512 ? .125f : -.25f);
    }
    Convolver reference;
    reference.loadImpulseResponse (Samples (ir), rate, Convolver::Stereo::yes,
                                   Convolver::Trim::no, Convolver::Normalise::yes);
    reference.prepare ({ rate, chunkSize, 2 });
    auto dry = std::make_unique<AmpProcessor>();
    auto wet = std::make_unique<AmpProcessor>();
    wet->engine.setCab (std::move (ir), rate);
    for (auto* p : { dry.get(), wet.get() })
    {
        for (int id : { shapeOn, ampOn, pitchOn, doubleOn, matchOn }) p->setValue (id, 0);
        p->setValue (cabOn, p == wet.get() ? 1.f : 0.f);
        p->prepareToPlay (rate, 257);
    }
    require (dry->getLatencySamples() == wet->getLatencySamples(), "Cabinet latency changed");
    constexpr int sizes[] { 32, 64, 1, 127, 128, 93, 65 };
    int pos = 0;
    float peak = 0, tail = 0;
    for (int n = 0; pos < 72000; ++n)
    {
        const int count = sizes[n % std::size (sizes)];
        Samples a (2, count);
        a.clear();
        if (pos == 0)
            for (int ch = 0; ch < 2; ++ch) a.setSample (ch, 0, .25f);
        Samples b (a);
        checkAudio (*dry, a);
        checkAudio (*wet, b);
        auto block = dsp::AudioBlock<float> (a);
        reference.process (dsp::ProcessContextReplacing<float> (block));
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < count; ++i)
            {
                const auto sample = b.getSample (ch, i);
                require (std::abs (sample - a.getSample (ch, i)) < 2.e-6f, "Stereo cabinet tail mismatch");
                peak = std::max (peak, std::abs (sample));
                if (pos + i >= 65535) tail = std::max (tail, std::abs (sample));
            }
        pos += count;
    }
    require (peak > .001f && tail > .001f, "Missing cabinet response or tail");
    std::cout << "PASS Stereo cabinet head, boundary and final tap against uniform convolution\n";
}

void checkDouble()
{
    constexpr int length = 16384;
    auto amp = std::make_unique<AmpProcessor>();
    auto layout = amp->getBusesLayout();
    layout.getChannelSet (true, 0) = AudioChannelSet::mono();
    require (amp->setBusesLayout (layout), "Double requires mono to stereo");
    amp->prepareToPlay (48000, 64);
    amp->setValue (loCut, normalise (loCut, 65));
    amp->setValue (hiCut, normalise (hiCut, 8500));
    require (amp->hasSingleInput() && amp->hasStereoOutput(), "Incorrect bus indication");
    const int delay = amp->getLatencySamples();
    auto render = [&] (bool enabled, float ms)
    {
        amp->reset();
        amp->setValue (doubleOn, (float) enabled);
        amp->setValue (spread, normalise (spread, ms));
        Samples audio (amp->getTotalNumOutputChannels(), length);
        for (int i = 0; i < length; ++i)
        {
            const auto x = i % 4096;
            audio.setSample (0, i, x < 2600 ? .12f * std::cos (.051f * x) : 0.f);
            if (audio.getNumChannels() == 2) audio.setSample (1, i, .7f);
        }
        checkAudio (*amp, audio);
        require (amp->getLatencySamples() == delay, "Double moved the direct guitar");
        return audio;
    };
    const auto centre = render (false, 12);
    const auto tight = render (true, 6);
    const auto normal = render (true, 12);
    const auto loose = render (true, 24);
    double sideEnergy = 0, lowerRange = 0, upperRange = 0;
    for (int i = 0; i < length; ++i)
    {
        const float ref = centre.getSample (0, i);
        require (centre.getSample (1, i) == ref, "Double off altered the centre");
        for (auto* audio : { &tight, &normal, &loose })
        {
            const float fold = .5f * (audio->getSample (0, i) + audio->getSample (1, i));
            require (std::abs (fold - ref) < 2.e-6f, "Double collapsed in mono");
        }
        sideEnergy += square (tight.getSample (0, i) - tight.getSample (1, i));
        lowerRange += square (normal.getSample (0, i) - tight.getSample (0, i));
        upperRange += square (loose.getSample (0, i) - normal.getSample (0, i));
    }
    require (sideEnergy > .01 && lowerRange > .01 && upperRange > .01, "No stereo separation or Spread control");
    // The cabinet signal repeats identically. Only a new pick in the DI
    // should move the taps, even if the amplified note sustains throughout.
    auto repeatDifference = [] (bool attacks)
    {
        Doubler effect;
        effect.prepare (48000);
        effect.configure (true, 12, true);
        constexpr int period = 8192;
        std::array<float, period> first {};
        float difference = 0;
        for (int pass = 0; pass < 2; ++pass)
            for (int i = 0; i < period; ++i)
            {
                const float sample = .1f * std::sin (MathConstants<float>::twoPi * i / 32);
                float left = sample, right = sample;
                const float di = attacks && i > 3200 ? 0.f : sample;
                effect.process (left, right, di);
                if (pass == 0) first[(size_t) i] = left;
                else if (i >= 2000) difference = jmax (difference, std::abs (first[(size_t) i] - left));
            }
        return difference;
    };
    require (repeatDifference (false) < 1.e-5f && repeatDifference (true) > .005f,
             "Double must retime on the pick and stay still during sustain");
    layout.getChannelSet (false, 0) = AudioChannelSet::mono();
    require (amp->setBusesLayout (layout), "Double mono output");
    amp->prepareToPlay (48000, 64);
    require (! amp->hasStereoOutput(), "Mono output mistaken for stereo");
    const auto mono = render (false, 12);
    const auto enabled = render (true, 24);
    for (int i = 0; i < length; ++i)
        require (mono.getSample (0, i) == enabled.getSample (0, i), "Double altered mono output");
    std::cout << "PASS Double 1-in/2-out, 6/12/24 ms, mono fold, latency and mono bus\n";
}

void checkLatency (AmpProcessor& plugin)
{
    plugin.restoreDefaults();
    plugin.setValue (power, 0);
    for (auto rate : { 44100, 48000, 88200, 96000, 192000 })
    {
        plugin.prepareToPlay (rate, 127);
        const int latencySamples = 11 + roundToInt (.0075 * rate);
        require (plugin.getLatencySamples() == latencySamples, "Latency mismatch");
        Samples block (2, 127);
        for (int start = 0; start < latencySamples + 127; start += 127)
        {
            block.clear();
            if (start == 0) block.setSample (1, 0, .25f);
            checkAudio (plugin, block);
            for (int i = 0; i < 127; ++i)
                require (block.getSample (1, i) == (start + i == latencySamples ? .25f : 0.f),
                         "Bypass sample misaligned");
        }
    }
    std::cout << "PASS Bypass alignment at five rates across 127-sample blocks\n";
}

void checkSampleRateLevels (AmpProcessor& plugin)
{
    plugin.restoreDefaults();
    plugin.setValue (shapeOn, 0);
    auto levelDb = [&] (int rate)
    {
        const int count = rate / 4;
        plugin.prepareToPlay (rate, count);
        Samples audio (2, count);
        audio.clear();
        for (int i = 0; i < count; ++i)
        {
            const double phase = MathConstants<double>::twoPi * i / rate;
            audio.setSample (0, i, (float) (.06 * std::sin (84 * phase) + .03 * std::sin (220 * phase)));
        }
        checkAudio (plugin, audio);
        return Decibels::gainToDecibels (audio.getRMSLevel (0, count / 2, count / 2));
    };
    for (const auto stage : { ampOn, cabOn })
    {
        plugin.setValue (ampOn, stage == ampOn ? 1.f : 0.f);
        plugin.setValue (cabOn, stage == cabOn ? 1.f : 0.f);
        const float reference = levelDb (48000);
        require (reference > -60.f, "Silent calibration reference");
        for (int rate : { 88200, 96000, 192000, 48000 })
            require (std::abs (levelDb (rate) - reference) < 2.f,
                     "Level changed with sample rate: " + String (controls[stage].name) + " " + String (rate));
    }
    std::cout << "PASS Amp and cabinet gain across sample rate changes\n";
}

void benchmark (int rate, int blockSize, int semitones, int channels = 2,
                bool singleJack = false, bool doubling = false, bool sheep = false, bool saturate = false)
{
    using Clock = std::chrono::steady_clock;
    if (singleJack) AudioProcessor::setTypeOfNextNewPlugin (AudioProcessor::wrapperType_Standalone);
    auto plugin = std::make_unique<AmpProcessor>();
    AudioProcessor::setTypeOfNextNewPlugin (AudioProcessor::wrapperType_Undefined);
    if (channels == 1)
    {
        auto layout = plugin->getBusesLayout();
        layout.getChannelSet (true, 0) = AudioChannelSet::mono();
        layout.getChannelSet (false, 0) = AudioChannelSet::mono();
        require (plugin->setBusesLayout (layout), "Benchmark mono layout");
    }
    plugin->prepareToPlay (rate, blockSize);
    if (sheep)
    {
        plugin->setValue (voiceMode, 1);
        plugin->setValue (compOn, 1);
        plugin->setValue (chorusOn, 1);
        plugin->setValue (sheepDouble, 1);
    }
    else if (doubling)
    {
        plugin->setValue (doubleOn, 1);
        plugin->setValue (low, .43f);
        plugin->setValue (mid, .60f);
        plugin->setValue (high, .61f);
        plugin->setValue (presence, .57f);
    }
    if (saturate)
    {
        plugin->setValue (warmOn, 1);
        plugin->setValue (warmDepth, .85f);
    }
    if (semitones != 0)
    {
        plugin->setValue (parallel, 1);
        plugin->setValue (thicken, .32f);
        plugin->setValue (whammy, normalise (whammy, (float) semitones));
    }
    Samples signal (channels, blockSize);
    MidiBuffer midi;
    Random random (5001);
    std::vector<double> timings;
    timings.reserve ((size_t) (rate * 4 / blockSize + 1));
    for (int start = 0; start < rate * 4; start += blockSize)
    {
        for (int ch = 0; ch < channels; ++ch)
            for (int i = 0; i < blockSize; ++i)
                signal.setSample (ch, i, .08f * (random.nextFloat() - .5f));
        const auto begin = Clock::now();
        plugin->processBlock (signal, midi);
        const auto end = Clock::now();
        if (start >= rate)
            timings.push_back (std::chrono::duration<double, std::micro> (end - begin).count());
    }
    // Each position in the amp's 128-frame cycle gets its own median.
    // A periodic hotspot can hide in an otherwise healthy mean.
    if (blockSize == 32 || blockSize == 64)
    {
        const int period = AmpConvolution::block / blockSize;
        const int first = (rate + blockSize - 1) / blockSize;
        String phases = "128-frame cycle medians (us)";
        for (int phase = 0; phase < period; ++phase)
        {
            std::vector<double> group;
            for (size_t i = (size_t) ((phase + period - first % period) % period); i < timings.size(); i += (size_t) period)
                group.push_back (timings[i]);
            std::sort (group.begin(), group.end());
            phases += " " + String (group[group.size() / 2], 2);
        }
        std::cout << phases << "\n";
    }
    std::sort (timings.begin(), timings.end());
    if (blockSize == 32 || blockSize == 64)
        std::cout << "Cycle p99.9 " << timings[timings.size() * 999 / 1000] << " us\n";
    const auto total = std::accumulate (timings.begin(), timings.end(), 0.);
    const double budget = 1.e6 * blockSize / rate;
    const auto late = timings.end() - std::upper_bound (timings.begin(), timings.end(), budget);
    std::cout << rate << " Hz, " << channels << "ch " << (singleJack ? "one jack " : "")
              << (saturate ? String ("WARM 85%") : sheep ? String ("Sheep all FX") : semitones ? "parallel " + String (semitones) : doubling ? String ("Double + Tone") : String ("default"))
              << " / " << blockSize << " frames: average " << total / timings.size() << " us, p99 "
              << timings[timings.size() * 99 / 100] << " us, p99.9 " << timings[timings.size() * 999 / 1000]
              << " us, max " << timings.back()
              << " us, budget " << budget << " us, late " << late << "/" << timings.size() << "\n";
}

void checkAmpStages()
{
    // Exercise different histories for the two parallel voices. A missed
    // capacitor update becomes audible on the first move away from noon.
    {
        AmpTone model;
        model.prepare (96000);
        AmpTone::Channel regular[2], paired[2];
        std::array<AmpTone::Frame, 32> scratch;
        Random random (7138);
        for (int block = 0; block < 180; ++block)
        {
            if (block == 50) model.set (.4f, .63f, .7f, .5f, false);
            if (block == 110) model.set (.5f, .5f, .5f, .5f, false);
            const auto frames = model.render (scratch.data(), 32);
            for (int lane = 0; lane < 2; ++lane)
            {
                const bool fast = model.linkedAtNoon (paired[lane], frames);
                require (fast == (block < 50), "Noon path used after a tone change");
                for (int i = 0; i < 32; ++i)
                {
                    const float x = random.nextFloat() - .5f, y = random.nextFloat() - .5f;
                    const float a = model.beforeClip (regular[lane], frames[i], x);
                    const float b = model.afterClip (regular[lane], frames[i], y);
                    if (fast)
                    {
                        model.trackNoon (paired[lane], x, y);
                        require (a == x && b == y, "Non-neutral tone at noon");
                    }
                    else
                    {
                        require (a == model.beforeClip (paired[lane], frames[i], x)
                                 && b == model.afterClip (paired[lane], frames[i], y), "Parallel tone history mismatch");
                    }
                }
            }
        }
    }
    AmpTone tone;
    tone.prepare (48000);
    tone.set (.8f, .25f, .75f, 1.f, true);
    AmpTone::Frame scratch;
    const auto& frame = tone.render (&scratch, 1)[0];
    AmpTone::Channel quiet, loud;
    double loading = 0, softPower = 0, hardPower = 0;
    for (int i = 0; i < 4800; ++i)
    {
        const float sample = std::sin (MathConstants<float>::twoPi * i / 8);
        const float filtered = tone.beforeClip (quiet, frame, sample);
        loading += square (filtered - sample);
        const float soft = tone.powerStage (quiet, frame, sample * .05f) / .05f;
        const float hard = tone.powerStage (loud, frame, sample);
        if (i >= 2400)
        {
            softPower += square (soft);
            hardPower += square (hard);
        }
    }
    require (loading > 1, "Tone did not change the input to the clipper");
    require (softPower > 1.1 * hardPower, "Presence lost its level-dependent feedback");
    std::cout << "PASS Tone loading before clipping and level-dependent Presence\n";
}

void checkSteps()
{
    auto plugin = std::make_unique<AmpProcessor>();
    for (int id : { low, mid, high, presence })
    {
        auto& parameter = *plugin->params[(size_t) id];
        require (parameter.isDiscrete() && parameter.getNumSteps() == 101, "Tone host steps");
        for (int n = 0; n <= 100; ++n)
        {
            // Include values between detents coming from a 1.3 automation lane.
            parameter.setValue (std::min (1.f, .01f * n + .004f));
            require (std::abs (parameter.getValue() - .01f * n) < 1.e-6f
                     && parameter.getCurrentValueAsText() == String (n / 10., 1), "Tone automation or display");
        }
        parameter.setValue (parameter.getValueForText ("6.47"));
        require (parameter.getCurrentValueAsText() == "6.5", "Typed Tone value was not rounded");
    }
    auto& rate = *plugin->params[chorusRate];
    require (rate.getNumSteps() == 251, "Chorus Rate step count");
    rate.setValue (1.f);
    require (rate.getValue() == 1.f, "AU Chorus Rate endpoint");
    auto& spacing = *plugin->params[spread];
    require (spacing.isDiscrete() && spacing.getNumSteps() == 3, "Double must be discrete");
    for (int i = 0; i <= 100; ++i)
    {
        spacing.setValue (i / 100.f);
        const float actual = spacing.getValue();
        require ((actual == 0 || actual == .5f || actual == 1)
                 && std::abs (actual - i / 100.f) <= .25f
                 && spacing.getCurrentValueAsText() == display (spread, i / 100.f), "Continuous Double value");
    }
    std::cout << "PASS 101 Tone values and three host Double positions\n";
}

void checkResponse()
{
    EqResponse graph;
    auto amp = std::make_unique<AmpProcessor>();
    for (auto id : { shapeOn, pitchOn, cabOn, ampOn }) amp->setValue (id, 0);
    amp->setValue (loCut, normalise (loCut, 91));
    amp->setValue (hiCut, normalise (hiCut, 8200));
    amp->engine.capture.setCurve ({ 1, 2, 3, -3, -1, 1, 2, 1, -1, -3 }, true);
    ToneCapture::Profile reference;
    reference.enabled = reference.hasTarget = true;
    reference.curve = { -1, -2, 0, 1, 2, 2, 1, -2, 3, 2 };
    amp->engine.reference.setProfile (reference);
    const auto inputProfile = amp->engine.capture.readProfile();
    double worst = 0;
    for (int rate : { 44100, 48000, 96000, 192000 })
    {
        amp->prepareToPlay (rate, 256);
        AmpTone tone;
        tone.prepare (rate);
        tone.set (.28f, .74f, .83f, .19f, true);
        AmpTone::Frame scratch;
        const auto frame = tone.render (&scratch, 1)[0];
        for (int hz : { 60, 140, 500, 1800, 5500, 12000 })
        {
            Samples audio (2, rate / 2);
            AmpTone::Channel channel;
            double inEnergy = 0, outEnergy = 0;
            for (int i = 0; i < audio.getNumSamples(); ++i)
            {
                const float x = (float) std::sin (MathConstants<double>::twoPi * i * hz / rate);
                audio.setSample (0, i, .1f * x);
                audio.setSample (1, i, .1f * x);
                const float inputSample = x * 1.e-5f;
                const float loaded = tone.beforeClip (channel, frame, inputSample);
                const float y = tone.powerStage (channel, frame, tone.afterClip (channel, frame, loaded));
                if (i < rate / 4) continue;
                inEnergy += square (inputSample);
                outEnergy += square (y);
            }
            const double measuredAmp = 10 * std::log10 (outEnergy / inEnergy);
            const double predictedAmp = 20 * std::log10 (tone.smallSignalGain (hz));
            worst = std::max (worst, std::abs (measuredAmp - predictedAmp));
            amp->reset();
            const auto before = audio.getRMSLevel (0, rate / 4, rate / 4);
            checkAudio (*amp, audio);
            const auto after = audio.getRMSLevel (0, rate / 4, rate / 4);
            auto values = amp->parameterValues();
            graph.configure (rate, values, inputProfile, reference);
            const auto measuredEQ = 20 * std::log10 (after / before);
            worst = std::max (worst, std::abs (measuredEQ - graph.db (hz)));
            values[ampOn] = 1;
            values[low] = .28f;
            values[mid] = .74f;
            values[high] = .83f;
            values[presence] = .19f;
            graph.configure (rate, values, inputProfile, reference);
            worst = std::max (worst, std::abs (measuredEQ + measuredAmp - graph.db (hz)));
            values[referenceOn] = 0;
            graph.configure (rate, values, inputProfile, reference);
            require (graph.db (hz, EqResponse::View::reference) == 0
                     && graph.db (hz, EqResponse::View::di) != 0, "Before also bypassed DI");
            values[bypass] = 1;
            graph.configure (rate, values, inputProfile, reference);
            require (graph.db (hz) == 0, "EQ trace when bypassed");
        }
    }
    require (worst < .01, "EQ response error in dB " + String (worst, 6));
    std::cout << "PASS Tone circuit, Match, cuts and displayed EQ at 24 points. Max error " << worst << " dB\n";
}

// Exercise the editor attachments and the actual chain, including the cabinet.
// A responsive animation alone cannot prove that a fader reaches the DSP.
void checkToneFaders (AmpProcessor& plugin, Component& panel)
{
    static constexpr int length = 16384, window = 4096;
    Samples noise (2, length);
    juce::Random random (4726);
    for (int i = 0; i < length; ++i)
        noise.setSample (0, i, (random.nextFloat() - .5f) * .15f);
    noise.copyFrom (1, 0, noise, 0, 0, length);
    dsp::FFT fft (12);
    dsp::WindowingFunction<float> hann (window, dsp::WindowingFunction<float>::hann);
    auto measure = [&]
    {
        plugin.reset();
        Samples audio (noise);
        checkAudio (plugin, audio);
        std::array<float, 2 * window> data {};
        std::copy_n (audio.getReadPointer (0, length - window), window, data.begin());
        hann.multiplyWithWindowingTable (data.data(), window);
        fft.performFrequencyOnlyForwardTransform (data.data(), true);
        std::array<float, 4> energy {};
        const int centres[] { 112, 740, 2350, 4800 };
        for (size_t k = 0; k < energy.size(); ++k)
        {
            const int bin = roundToInt (centres[k] * window / 48000.0);
            for (int b = bin - 2; b <= bin + 2; ++b)
                energy[k] += data[(size_t) b] * data[(size_t) b];
        }
        return energy;
    };
    const auto flat = measure();
    for (int id : { low, mid, high, presence })
    {
        auto* fader = dynamic_cast<Slider*> (panel.findChildWithID (controls[(size_t) id].id));
        require (fader != nullptr, "Missing tone fader");
        const auto band = (size_t) (id - low);
        for (float position : { 2.5f, 7.5f })
        {
            fader->setValue (normalise (id, position), sendNotificationSync);
            const auto measured = measure();
            const float delta = 10 * std::log10 (measured[band] / flat[band]);
            std::cout << fader->getName() << " at " << position << " changes its band by " << delta << " dB\n";
            require (position < 5 ? delta < -.5f : delta > .5f, fader->getName() + " failed direction");
        }
        fader->setValue (.5, sendNotificationSync);
    }
    require (measure() == flat, "Flat tone did not restore audio");
    // A shared tone stack changes the treble range when the mid tap moves.
    auto highRange = [&] (float midValue)
    {
        plugin.setValue (mid, midValue);
        plugin.setValue (high, .2f);
        const auto dark = measure();
        plugin.setValue (high, .8f);
        return 10 * std::log10 (measure()[2] / dark[2]);
    };
    const float scooped = highRange (.1f);
    const float full = highRange (.9f);
    require (std::abs (scooped - full) > .5f, "Treble does not interact with Mid");
    plugin.setValue (mid, .5f);
    plugin.setValue (high, .5f);
    measure();
    // Send a full boost while audio is flowing, at a host block boundary.
    Samples reference (noise);
    checkAudio (plugin, reference);
    measure();
    plugin.setValue (presence, 1.f);
    Samples changed (noise);
    checkAudio (plugin, changed);
    changed.addFrom (0, 0, reference, 0, 0, length, -1.f);
    require (changed.getMagnitude (0, 0, 4) < .005f && changed.getMagnitude (0, 1024, 4096) > .01f,
             "Expected a smooth change into full Presence");
    plugin.setValue (presence, .5f);
    std::cout << "PASS Four editor faders, noon, feedback ramp, High range at Mid 1/9: "
              << scooped << "/" << full << " dB\n";
}

void checkPitch (AmpProcessor& plugin)
{
    plugin.restoreDefaults();
    plugin.prepareToPlay (48000, 16384);
    for (int id : { shapeOn, ampOn, cabOn }) plugin.setValue (id, 0);
    plugin.setValue (pitchCut, 1);
    auto render = [&]
    {
        plugin.reset();
        Samples block (2, 16384);
        block.clear();
        block.setSample (0, 0, .125f);
        for (int i = 1024; i < block.getNumSamples(); ++i)
            block.setSample (0, i, .125f * std::sin (.0144f * i));
        checkAudio (plugin, block);
        return block;
    };
    plugin.setValue (whammy, normalise (whammy, 12));
    plugin.setValue (thicken, 1);
    require (render().getSample (0, plugin.getLatencySamples()) == .125f, "Unison octave timing");
    plugin.setValue (thicken, 0);
    plugin.setValue (whammy, normalise (whammy, -5));
    auto normal = render();
    plugin.setValue (latency, 1);
    auto fast = render();
    fast.addFrom (0, 0, normal, 0, 0, 16384, -1.f);
    require (fast.getMagnitude (0, 8192, 8192) > .0001f, "Fast inactive for a held pitch");
    require (plugin.getLatencySamples() == 371, "Fast changed the host timing");
    std::cout << "PASS Pitch unison alignment and Fast for a held interval\n";
}

void checkLiveControls (AmpProcessor& plugin)
{
    plugin.restoreDefaults();
    plugin.prepareToPlay (48000, 128);
    Samples block (2, 128);
    block.clear();
    int time = 0;
    auto play = [&]
    {
        for (int i = 0; i < 128; ++i)
        {
            const auto phase = MathConstants<double>::twoPi * 81.4 * time++ / 48000;
            block.setSample (0, i, .08f * (float) std::sin (phase));
            block.setSample (1, i, .08f * (float) std::cos (phase));
        }
        checkAudio (plugin, block);
    };
    for (int id : { power, bypass, ampOn, cabOn, loFi, loCut, hiCut, doubleOn, spread, low, mid, high,
                    presence, referenceOn, referenceAmount, referenceSmooth })
    {
        plugin.restoreDefaults();
        if (id == spread) plugin.setValue (doubleOn, 1);
        if (id >= referenceOn)
            plugin.engine.reference.setCurve ({ 4, -3, 2, -2, 1, -1, 3, -3, 2, 1 }, true);
        plugin.setValue (gate, 0);
        plugin.reset();
        time = 0;
        for (int step = 0; step < 8; ++step)
        {
            const bool on = step % 2 == 0;
            const bool cut = id == loCut || id == hiCut;
            plugin.setValue (id, cut ? (on ? .92f : .01f) : (float) on);
            const float previous = block.getSample (0, 127);
            for (int n = 0; n < 31; ++n)
            {
                play();
                if (step > 0 && n == 0)
                    require (std::abs (block.getSample (0, 0) - previous) < .08f,
                             "Discontinuous switch " + String (controls[(size_t) id].name));
                require (block.getMagnitude (0, 128) < 1.5f, "Filter transient " + String (controls[(size_t) id].name));
            }
        }
    }
    // Retarget faster than the fade duration, then release to unity.
    for (int i = 0; i < 20; ++i)
    {
        plugin.setValue (hiCut, i % 2 == 0 ? .91f : .02f);
        play();
        require (block.getMagnitude (0, 128) < 1.5f, "Rapid cut automation spike");
    }
    plugin.setValue (hiCut, 1);
    plugin.setValue (power, 0);
    for (int i = 0; i < 8; ++i) play();
    const auto phase = MathConstants<double>::twoPi * 81.4 * (time - 1 - plugin.getLatencySamples()) / 48000;
    require (block.getSample (0, 127) == .08f * (float) std::sin (phase), "Live bypass lost alignment");
    std::cout << "PASS Sustained-note switching, automated filter jumps and bypass timing\n";
}

void checkReactivation (AmpProcessor& plugin)
{
    plugin.prepareToPlay (48000, 4096);
    Samples block (2, 4096);
    for (int id : { ampOn, cabOn, loFi, dirt, chug, matchOn, amount, referenceOn, referenceAmount })
    {
        plugin.restoreDefaults();
        plugin.reset();
        plugin.setValue (gate, 0);
        ToneCurve profile {};
        profile[1] = 9;
        plugin.engine.capture.setCurve (profile, true);
        plugin.engine.reference.setCurve ({ 4, 3, 2, 1 }, true);
        plugin.setValue (id, 1);
        for (int i = 0; i < block.getNumSamples(); ++i)
            for (int ch = 0; ch < 2; ++ch)
                block.setSample (ch, i, .15f * std::sin (.041f * i));
        checkAudio (plugin, block);
        require (block.getMagnitude (0, 4096) > .001f, "No sound before switching");
        plugin.setValue (id, 0);
        for (int i = 0; i < 8; ++i)
        {
            block.clear();
            checkAudio (plugin, block);
        }
        const auto quiet = block.getMagnitude (0, 4096);
        plugin.setValue (id, 1);
        block.clear();
        checkAudio (plugin, block);
        const auto peak = block.getMagnitude (0, 4096);
        require (peak < 1.e-6f, String ("Stale audio when enabling ") + controls[(size_t) id].name
                                  + " previous " + String (quiet, 8) + " current " + String (peak, 8));
    }
    plugin.restoreDefaults();
    std::cout << "PASS No frozen audio on reactivation\n";
}

Button& findButton (Component& panel, const String& name)
{
    for (auto* child : panel.getChildren())
        if (auto* b = dynamic_cast<Button*> (child))
            if (b->getName() == name) return *b;
    throw std::runtime_error (("Missing button " + name).toStdString());
}

void checkHostedMonitoring()
{
    struct Listener final : AudioProcessorListener
    {
        void audioProcessorParameterChanged (AudioProcessor*, int, float) override {}
        void audioProcessorChanged (AudioProcessor* p, const ChangeDetails& d) override
        {
            if (d.latencyChanged) delays.push_back (p->getLatencySamples());
        }
        std::vector<int> delays;
    };

    for (auto type : { AudioProcessor::wrapperType_AudioUnit, AudioProcessor::wrapperType_VST3 })
    {
        auto create = [type]
        {
            AudioProcessor::setTypeOfNextNewPlugin (type);
            auto p = std::make_unique<AmpProcessor>();
            AudioProcessor::setTypeOfNextNewPlugin (AudioProcessor::wrapperType_Undefined);
            return p;
        };
        // Opt in while sounding a note, without resetting either read head.
        struct HeldNote
        {
            float initial, shift, octave, shape, dirtLevel;
            int changeBlock = 128;
            bool reverse = false;
        };
        constexpr HeldNote notes[] {
            { 12, 12, 0, 0, 0 }, { -12, -12, 0, 0, 0 }, { -5, -5, 0, 1, .15f },
            { 0, 0, 0, 1, 0 }, { 0, 0, .5f, 1, .15f }, { 0, 0, 1, 1, 0 },
            // Change direction on the same block as opt-in or one block later.
            { 0, 12, 0, 0, 0 }, { 0, 12, 0, 0, 0, 129 }, { 12, -12, 0, 0, 0 },
            { 12, -12, 1, 0, 0 }, { -12, 12, 1, 0, 0 },
            { 0, 12, 0, 0, 0, 128, true }, { 12, -12, 0, 0, 0, 128, true }
        };
        for (const auto& [initial, shift, octave, shape, dirtLevel, changeBlock, reverse] : notes)
        {
            auto held = create();
            for (int id : { matchOn, ampOn, cabOn, gate })
                held->setValue (id, 0);
            held->setValue (shapeOn, shape);
            held->setValue (dirt, dirtLevel);
            held->setValue (thicken, octave);
            held->setValue (whammy, normalise (whammy, initial));
            held->prepareToPlay (48000, 64);
            require (held->getLatencySamples() == 371, "Wrong initial held-note latency");
            Samples audio (2, 64);
            int quiet = 0, longest = 0;
            float previous = 0, jump = 0;
            for (int block = 0; block < 144; ++block)
            {
                if (block == changeBlock && shift != initial)
                    held->setValue (whammy, normalise (whammy, shift));
                if (block == 128) held->setLowLatency (true);
                if (reverse && block == 129) held->setLowLatency (false);
                for (int i = 0; i < 64; ++i)
                    for (int ch = 0; ch < 2; ++ch)
                        audio.setSample (ch, i, .2f * std::sin (.029f * (block * 64 + i)));
                checkAudio (*held, audio);
                if (block == 127) require (audio.getMagnitude (0, 64) > .025f, "Missing sustained note");
                for (int i = 0; i < 64; ++i)
                {
                    const float sample = audio.getSample (0, i);
                    if (block >= 128)
                    {
                        quiet = std::abs (sample) < .0001f ? quiet + 1 : 0;
                        longest = std::max (longest, quiet);
                        jump = std::max (jump, std::abs (sample - previous));
                    }
                    previous = sample;
                }
            }
            const int delay = reverse ? 371 : shift > 0 ? 190 : 59;
            for (int retry = 0; retry < 20 && held->getLatencySamples() != delay; ++retry)
                MessageManager::getInstance()->runDispatchLoopUntil (20);
            require (held->getLatencySamples() == delay && held->engine.monitoringLatency() == delay,
                     "Wrong held-note monitoring latency");
            std::cout << "First pitch transition " << initial << " -> " << shift << " at " << changeBlock
                      << (reverse ? " (immediate return)" : "")
                      << ", octave " << octave << ", silent samples " << longest << ", largest step " << jump << "\n";
            const float stepLimit = octave == 1 ? .01f : .03f;
            require (longest < 8 && jump < stepLimit, "First live pitch switch interrupted a held note");
        }
        Listener listener;
        auto p = create();
        p->prepareToPlay (48000, 64);
        require (! p->lowLatency() && p->getLatencySamples() == 371, "Standard insert default");
        p->addListener (&listener);
        {
            std::unique_ptr<AudioProcessorEditor> editor (p->createEditor());
            auto& button = findButton (*editor->getChildComponent (0), "Low Latency");
            button.onClick();
            require (button.getToggleState() && p->lowLatency() && p->getLatencySamples() == 59,
                     "Monitoring switch did not notify host");
        }
        auto verify = [&] (int delay)
        {
            // Exercise host automation with no editor attached.
            for (int retry = 0; retry < 20 && p->getLatencySamples() != delay; ++retry)
                MessageManager::getInstance()->runDispatchLoopUntil (20);
            require (p->getLatencySamples() == delay, "Stale plug-in latency");
            require (p->engine.monitoringLatency() == delay, "Stale latency while stopped");
            p->reset();
            Samples audio (2, 64);
            MidiBuffer midi;
            for (int start = 0; start <= delay; start += 64)
            {
                audio.clear();
                if (start == 0) audio.setSample (1, 0, .25f);
                p->processBlockBypassed (audio, midi);
                for (int i = 0; i < 64; ++i)
                    require (audio.getSample (1, i) == (start + i == delay ? .25f : 0.f),
                             "Host bypass compensation");
            }
            require (p->engine.monitoringLatency() == delay, "Host and DSP timing differ");
        };
        verify (59);
        MemoryBlock state;
        p->getStateInformation (state);
        auto recalled = create();
        recalled->setStateInformation (state.getData(), (int) state.getSize());
        recalled->prepareToPlay (48000, 64);
        require (recalled->lowLatency() && recalled->getLatencySamples() == 59, "Monitoring state before prepare");
        p->params[whammy]->setValueNotifyingHost (normalise (whammy, -5.f));
        verify (59);
        p->params[whammy]->setValueNotifyingHost (normalise (whammy, 7.f));
        verify (190);
        p->params[voiceMode]->setValueNotifyingHost (1);
        verify (59);
        p->params[voiceMode]->setValueNotifyingHost (0);
        verify (190);
        p->params[pitchOn]->setValueNotifyingHost (0);
        verify (59);
        require (listener.delays == std::vector<int> { 59, 190, 59, 190, 59 }, "Host latency notifications");
        p->removeListener (&listener);
        auto old = ValueTree::readFromData (state.getData(), state.getSize());
        old.removeProperty ("lowLatency", nullptr);
        MemoryOutputStream legacy;
        old.writeToStream (legacy);
        p->setStateInformation (legacy.getData(), (int) legacy.getDataSize());
        require (! p->lowLatency(), "Legacy project inherited short delay");
        verify (371);
        p->setStateInformation (state.getData(), (int) state.getSize());
        verify (59);
        p->prepareToPlay (96000, 128);
        verify (107);
        p->params[whammy]->setValueNotifyingHost (normalise (whammy, 12.f));
        verify (358);
        p->setLowLatency (false);
        verify (731);
    }
    std::cout << "PASS AU and VST3 editor, PDC, automation, bypass, project recall and rate changes\n";
}

void checkRuler (AmpProcessor& plugin, Component& view, int id)
{
    auto drag = [&] (Point<float> start, Point<float> end, int modifiers = ModifierKeys::leftButtonModifier)
    {
        const auto now = Time::getCurrentTime();
        MouseEvent down (Desktop::getInstance().getMainMouseSource(), start, modifiers,
                         0, 0, 0, 0, 0, &view, &view, now, start, now, 1, false);
        view.mouseDown (down);
        auto moved = down.withNewPosition (end);
        view.mouseDrag (moved);
        view.mouseUp (moved);
        return down;
    };
    auto value = [&] { return plugin.params[id]->getValue(); };
    const float previous = value();
    plugin.setValue (id, .75f);
    const Point<float> marker { 463, 300 };
    require (view.hitTest (28, 271) && view.hitTest (608, 300) && view.hitTest (463, 335), "Drive endpoints");
    for (Point<float> point : { Point<float> (144, 158), Point<float> (460, 122), marker })
    {
        require (view.hitTest ((int) point.x, (int) point.y) == (point == marker), "Drive hit outside ruler");
        const auto click = drag (point, point.translated (0, -100));
        view.mouseDoubleClick (click);
        MouseWheelDetails wheel {};
        wheel.deltaY = .5f;
        view.mouseWheelMove (click, wheel);
        view.keyPressed (KeyPress (KeyPress::upKey));
        drag (point, point.translated (60, 0), ModifierKeys::rightButtonModifier);
        if (point != marker) drag (point, marker);
        require (value() == .75f, "Drive changed without horizontal ruler drag");
    }
    drag ({ 150, 300 }, { 150, 380 });
    drag ({ 150, 300 }, { 151, 400 });
    require (value() == .75f, "Vertical motion on the ruler changed Drive");
    drag (marker, { 173, 160 });
    require (std::abs (value() - .25f) < 1.e-5f, "Drive followed vertical motion");
    drag ({ 173, 300 }, { 629, 300 });
    require (value() == 1.f, "Drive maximum");
    drag ({ 608, 300 }, { 1, 300 });
    require (value() == 0.f, "Ruler minimum");
    if (id == nylon)
    {
        auto& slider = dynamic_cast<Slider&> (view);
        require (slider.getTextFromValue (0.) == "Clean pickup"
                 && slider.getTextFromValue (.5) == "Equal mix"
                 && slider.getTextFromValue (1.) == "Nylon model", "NYLON source labels");
        drag ({ 28, 300 }, { 318, 300 });
        require (value() == .5f, "NYLON midpoint");
        drag ({ 318, 300 }, { 28, 300 });
    }
    drag ({ 28, 300 }, { 318, 300 }, ModifierKeys::leftButtonModifier | ModifierKeys::shiftModifier);
    require (value() > 0.f && value() < .1f, "Fine Drive drag");
    plugin.setValue (id, previous);
    std::cout << "PASS " << controls[(size_t) id].name << " only by horizontal drag on the bottom ruler\n";
}

void checkSpectrumScale()
{
    // A single differing sample must stay in the right FIR path until
    // it leaves the complete filter window, including a ring wrap.
    SpectrumWindow<9> window;
    window.prepare (48000, 20, 2000);
    auto filter = dsp::FilterDesign<float>::designFIRLowpassWindowMethod (
        1200.f, 48000., 32, dsp::WindowingFunction<float>::blackman);
    for (int i = 0; i < 600; ++i)
    {
        window.push (.25f, i == 506 ? -.25f : .25f);
        if (i < 500) continue;
        const auto [left, right] = window.lowpass (*filter);
        const int tap = i - 506;
        const float difference = tap >= 0 && tap <= 32 ? .5f * filter->getRawCoefficients()[tap] : 0.f;
        require (std::abs (left - right - difference) < 1.e-6f, "Spectrum lost the stereo FIR history");
    }
    require (GraphScale::position (20) == 0 && GraphScale::position (16000) == 1, "Spectrum bounds");
    auto plugin = std::make_unique<AmpProcessor>();
    const auto accent = Colours::red;
    OutputSpectrum graph (*plugin, accent);
    graph.setSize (274, 239);
    Samples signal (2, 4096);
    signal.clear();
    auto& feed = plugin->engine.outputFeed;
    feed.push (signal, 2);
    require (graph.setSuspended (true) && ! feed.enabled && feed.fifo.getNumReady() == 0, "Suspend display");
    feed.push (signal, 2);
    require (feed.fifo.getNumReady() == 0 && ! graph.setSuspended (true), "Hidden spectrum received audio");
    graph.selectView (OutputSpectrum::eq);
    require (graph.setSuspended (false) && ! feed.enabled, "Resumed EQ must not request audio");
    graph.selectView (OutputSpectrum::spectrum);
    require (feed.enabled, "Resume spectrum");
    for (int rate : { 44100, 48000, 96000, 192000 })
    {
        plugin->prepareToPlay (rate, signal.getNumSamples());
        auto peak = [&] (double hz, float level)
        {
            // Fill both analysis windows, including the bass low-pass history.
            // Opposite polarity catches accidental summation to mono.
            for (int start = 0; start < rate / 4; start += signal.getNumSamples())
            {
                for (int i = 0; i < signal.getNumSamples(); ++i)
                {
                    const auto phase = MathConstants<double>::twoPi * (start + i) * hz / rate;
                    const float sample = level * (float) std::sin (phase);
                    signal.setSample (0, i, sample);
                    signal.setSample (1, i, -sample);
                }
                plugin->engine.outputFeed.push (signal, 2);
                graph.update();
            }
            const auto image = graph.createComponentSnapshot (graph.getLocalBounds());
            Image::BitmapData pixels (image, Image::BitmapData::readOnly);
            for (int y = 0; y < pixels.height; ++y)
                for (int x = 0; x < pixels.width; ++x)
                    if (pixels.getPixelColour (x, y).getRed() > 220)
                        return Point<int> (x + 2, y + 2);
            return Point<int> (-1, -1);
        };
        for (double hz : { 20., 93.75, 375., 1500., 6000., 16000. })
        {
            const auto loud = peak (hz, .125f);
            const auto soft = peak (hz, .015625f);
            const auto x = 28 + 218 * std::log (hz / 20.) / std::log (800.);
            const auto db = 20 * std::log10 (.125) + 1.5 * std::log2 (hz / 1000.);
            const auto y = 207 - 132 * (1 + db / 60.);
            // Allow one FFT bin of scalloping at the inclusive upper boundary.
            require (std::abs (loud.x - x) < 3.5 && std::abs (loud.y - y) < (hz == 16000 ? 7 : 4.5),
                     "Spectrum peak at " + String (hz) + " Hz, rate " + String (rate));
            require (std::abs (soft.y - loud.y - 39.74) < 1.6, "Spectrum lost the 18 dB change");
        }
        for (double hz : { 10., 18000. })
            require (peak (hz, .125f).x < 0, "Out-of-range tone in spectrum");
    }
    std::cout << "PASS Spectrum 20 Hz to 16 kHz, 18 dB steps, opposite phases and rejected bands at four rates\n";
}

void exerciseControl (AmpProcessor& plugin, Component& view, int id)
{
    if (id == drive || id == nylon) return checkRuler (plugin, view, id);
    auto* parameter = plugin.params[(size_t) id];
    const float before = parameter->getValue();
    if (auto* slider = dynamic_cast<Slider*> (&view))
    {
        // Drag diagonally so that the dial can select its own axis.
        const juce::Point<float> start (5, 8);
        const auto now = Time::getCurrentTime();
        const MouseEvent down (Desktop::getInstance().getMainMouseSource(), start, ModifierKeys::leftButtonModifier,
                               0, 0, 0, 0, 0, slider, slider, now, start, now, 1, false);
        const float delta = before >= .5f ? -45.f : 45.f;
        auto drag = down.withNewPosition (start.translated (delta, -delta));
        slider->mouseDown (down);
        slider->mouseDrag (drag);
        slider->mouseUp (drag);
        require (physical (id, before) != physical (id, parameter->getValue()), "Drag failed " + view.getName());
        slider->mouseDoubleClick (down);
        if (id == low || id == input || id == output || id == whammy)
        {
            MouseWheelDetails wheel {};
            wheel.deltaY = .45f;
            slider->mouseWheelMove (down, wheel);
            const float step = id == low ? .1f : id == whammy ? 1.f : .5f;
            const float stepped = physical (id, before) + step;
            require (std::abs (physical (id, parameter->getValue()) - stepped) < .001f, "Wheel step");
            slider->keyPressed (KeyPress (KeyPress::downKey, ModifierKeys::shiftModifier, 0));
            require (std::abs (physical (id, parameter->getValue()) - (stepped - .1f)) < .001f, "Fine step");
            if (id == input || id == output)
            {
                auto meter = down.withNewPosition (juce::Point<float> (128.f, 12.f));
                const auto gain = parameter->getValue();
                slider->mouseDown (meter);
                slider->mouseUp (meter);
                slider->mouseDoubleClick (meter);
                require (parameter->getValue() == gain, "Meter reset changed gain");
            }
            slider->mouseDoubleClick (down);
        }
    }
    else if (auto* button = dynamic_cast<Button*> (&view))
    {
        button->setToggleState (before < .5f, sendNotificationSync);
        require (parameter->getValue() != before, "Toggle failed " + view.getName());
        button->setToggleState (before >= .5f, sendNotificationSync);
    }
    else
    {
        const int n = parameter->getNumSteps();
        require (n == view.getNumChildComponents() && n == (controls[(size_t) id].unit == Unit::spacing ? 3 : 2), "Option count " + view.getName());
        for (int i = 0; i < n; ++i)
        {
            auto* button = dynamic_cast<Button*> (view.getChildComponent (i));
            require (button && button->isEnabled(), "Missing option " + view.getName());
            button->onClick();
            require (parameter->getValue() == i / (n - 1.f) && button->getToggleState(), "Option click " + view.getName());
            if (controls[(size_t) id].unit == Unit::spacing)
                require (button->getButtonText() == String (spreadTimes[(size_t) i]) + " ms", "Spacing label");
        }
        plugin.setValue (id, before);
    }
    require (parameter->getValue() == before, "Reset failed " + view.getName());
}

void dropReference (AmpProcessor& plugin, AudioProcessorEditor& editor, const File& file)
{
    auto& panel = *editor.getChildComponent (0);
    auto& drag = dynamic_cast<FileDragAndDropTarget&> (editor);
    const Point<int> point = editor.getLocalPoint (&panel, findButton (panel, "Load reference").getBounds().getCentre());
    const StringArray files { file.getFullPathName() };
    require (drag.isInterestedInFileDrag (files), "Cannot drop a reference");
    const auto before = plugin.engine.reference.revision.load();
    drag.filesDropped (files, point.x, point.y);
    for (int i = 0; i < 300 && plugin.engine.reference.revision.load() == before; ++i)
        MessageManager::getInstance()->runDispatchLoopUntil (20);
    require (plugin.engine.reference.revision.load() != before
             && plugin.referenceName() == file.getFileNameWithoutExtension(), "Reference import failed");
}

void checkReference (AmpProcessor& plugin, AudioProcessorEditor& editor)
{
    auto& panel = *editor.getChildComponent (0);
    auto& capture = plugin.engine.reference;
    auto& button = findButton (panel, "Capture 5 s");
    auto* compare = panel.findChildWithID (controls[referenceOn].id);
    require (! button.isEnabled() && ! compare->isEnabled() && ! plugin.learnReference(), "Missing target");
    for (auto id : { shapeOn, pitchOn, ampOn, cabOn }) plugin.setValue (id, 0);

    // The two reference channels cancel if summed. Measure power per
    // channel and match the tilt, independent of playback gain.
    constexpr int rate = 48000;
    Samples wet (2, rate), dry (2, rate);
    wet.clear();
    dry.clear();
    for (int i = 0; i < rate; ++i)
    {
        float a = 0, b = 0;
        for (size_t k = 0; k < bandHz.size(); ++k)
        {
            const float s = .03f * (float) std::sin (MathConstants<double>::twoPi * bandHz[k] * i / rate);
            a += s;
            b += s * (.6f + .1f * (float) k);
        }
        dry.setSample (0, i, a);
        dry.setSample (1, i, a);
        wet.setSample (0, i, b * .5f);
        wet.setSample (1, i, -b * .5f);
    }
    TemporaryFile reference (".wav"), preset (".worm"), tooShort (".wav");
    auto stream = reference.getFile().createOutputStream();
    require (stream != nullptr, "Cannot write test reference");
    std::unique_ptr<AudioFormatWriter> writer (WavAudioFormat().createWriterFor (stream.get(), rate, 2, 24, {}, 0));
    require (writer != nullptr, "Cannot encode reference");
    stream.release();
    require (writer->writeFromAudioSampleBuffer (wet, 0, rate), "WAV export");
    writer.reset();
    dropReference (plugin, editor, reference.getFile());
    const auto target = capture.readProfile().target;
    require (target.back() > target.front() && plugin.cabName().isEmpty() && button.isEnabled()
             && ! compare->isEnabled(), "Wrong reference drop target");
    require (reference.getFile().deleteFile(), "Reference still locked");
    button.onClick();
    require (capture.request.load() != 0, "Capture did not start");
    auto render = [&] (int seconds)
    {
        plugin.reset();
        Samples outputAudio;
        for (int j = 0; j < seconds; ++j)
        {
            outputAudio.makeCopyOf (dry);
            checkAudio (plugin, outputAudio);
        }
        ReferenceMeter meter;
        meter.prepare (rate);
        for (int i = 0; i < rate; ++i) meter.addSample (0, outputAudio.getSample (0, i));
        return meter.levels();
    };
    const auto before = render (5);
    const auto learned = capture.readProfile();
    require (learned.enabled && learned.learned, "Missing reference result");
    // The editor timer may not have fired yet on a busy CI runner.
    for (int retry = 0; retry < 50 && ! compare->isEnabled(); ++retry)
        MessageManager::getInstance()->runDispatchLoopUntil (20);
    require (compare->isEnabled(), "Reference comparison did not become available");
    const auto after = render (2);
    auto distance = [&] (const ToneCurve& curve)
    {
        float error = 0;
        for (size_t i = 0; i < target.size(); ++i) error += std::abs (curve[i] - target[i]);
        return error;
    };
    require (distance (after) < distance (before) * .65f, "Match did not approach the reference");
    findButton (*compare, "BEFORE").onClick();
    require (render (2) == before, "Before includes correction");
    findButton (*compare, "AFTER").onClick();
    require (render (2) == after, "After differs from the learned correction");
    plugin.setValue (referenceAmount, 0);
    require (render (2) == before, "Zero amount is audible");
    plugin.setValue (referenceAmount, controls[referenceAmount].initial);
    button.onClick();
    render (1);
    button.onClick();
    require (! capture.request.load() && capture.readProfile().curve == learned.curve, "Reference cancel");
    button.onClick();
    render (5);
    require (capture.readProfile().curve == learned.curve, "Re-capture chased the previous correction");
    button.onClick();
    plugin.reset();
    feedTone (plugin, 5, 0, 110);
    require (capture.tooQuiet.load() && capture.readProfile().curve == learned.curve, "Quiet capture lost correction");
    writeImpulse (tooShort.getFile());
    ToneCurve original = target;
    require (ReferenceMeter::read (tooShort.getFile(), original).failed() && original == target, "Bad reference accepted");
    require (plugin.savePreset (preset.getFile()), "Reference save");
    const auto stale = capture.revision.load();
    plugin.restoreDefaults();
    require (! capture.readProfile().hasTarget && ! plugin.setReference (target, "Stale", stale), "Late reference commit");
    require (plugin.openPreset (preset.getFile()) && capture.readProfile().target == target && render (2) == after,
             "Reference lost on preset recall");
    plugin.copySound();
    plugin.clearReference();
    require (plugin.switchSound (true) && capture.readProfile().curve == learned.curve, "B lost reference");
    MemoryBlock state;
    plugin.getStateInformation (state);
    plugin.restoreDefaults();
    plugin.setStateInformation (state.getData(), (int) state.getSize());
    require (plugin.usingB() && capture.readProfile().target == target && render (2) == after, "Saved B lost target");
    require (plugin.switchSound (false) && ! capture.readProfile().hasTarget, "Reference leaked into A");
    plugin.restoreDefaults();
    std::cout << "PASS Wet reference drop, 5 s capture, re-capture, Before/After, quiet take and recall. Error "
              << distance (before) << " -> " << distance (after) << '\n';
}

// Compare the right output to an independent mono model. Diverge during
// a tone sweep, then send the same DI again while the two tails differ.
void checkDuplicatedGuitar()
{
    Sheep pair, reference;
    pair.prepare (48000., 2);
    reference.prepare (48000., 1);
    Settings settings {};
    for (size_t i = 0; i < settings.size(); ++i)
        settings[i] = controls[i].initial;
    settings[verbOn] = 0;
    Samples stereoBlock (2, 64), right (1, 64);
    for (int block = 0; block < 48; ++block)
    {
        if (block == 9) settings[body] = .25f;
        if (block == 12) settings[sheepHigh] = .85f;
        if (block == 17) settings[nylon] = .43f;
        pair.configure (settings);
        reference.configure (settings);
        for (int i = 0; i < 64; ++i)
        {
            const float left = .15f * std::sin (.031f * (block * 64 + i));
            const float sample = block == 13 && i == 27 ? -.72f : left;
            stereoBlock.setSample (0, i, left);
            stereoBlock.setSample (1, i, sample);
            right.setSample (0, i, sample);
        }
        pair.process (stereoBlock, 64, 2);
        reference.process (right, 64, 1);
        require (std::equal (right.getReadPointer (0), right.getReadPointer (0) + 64,
                             stereoBlock.getReadPointer (1)), "Lost nylon state on channel split");
    }
}

void checkSheep()
{
    auto app = std::make_unique<AmpProcessor>();
    auto& p = *app;
    p.setValue (drive, .68f);
    p.setValue (voiceMode, 1.f);
    p.setValue (nylon, .38f);
    p.setValue (body, .71f);
    p.setValue (chorusOn, 1.f);
    p.setValue (sheepSpread, 1.f);
    const auto saved = p.parameterValues();
    TemporaryFile preset (".blessed");
    require (p.savePreset (preset.getFile()), "Save Blessed");
    p.restoreDefaults();
    require (p.isSheep() && p.params[drive]->getValue() == .68f, "Reset Sheep changed Worm");
    require (p.openPreset (preset.getFile()) && p.parameterValues() == saved, "Blessed preset recall");
    p.copySound();
    p.setValue (voiceMode, 0);
    p.setValue (drive, .24f);
    require (p.switchSound (true) && p.parameterValues() == saved, "Recall Sheep from B");
    require (p.switchSound (false) && ! p.isSheep() && p.params[drive]->getValue() == .24f, "Recall Worm from A");

    // A quiet sinusoid stays below the detector knee. This catches phase
    // errors in the parallel blend as well as display-only EQ controls.
    p.setValue (voiceMode, 1);
    p.restoreDefaults();
    p.setValue (verbOn, 0);
    EqResponse graph;
    double worst = 0;
    for (int rate : { 44100, 48000, 96000 })
    {
        p.prepareToPlay (rate, 128);
        for (auto [mix, blend] : { std::pair { 1.f, 0.f }, { 1.f, .3f }, { 1.f, 1.f },
                                   { .5f, .3f }, { 0.f, .3f } })
        {
            p.setValue (nylon, mix);
            p.setValue (bridge, blend);
            graph.configure (rate, p.parameterValues(), {}, {});
            size_t column = 0;
            for (int hz : { 100, 160, 620, 1100, 4200, 8000 })
            {
                p.reset();
                Samples audio (2, rate / 2);
                for (int i = 0; i < audio.getNumSamples(); ++i)
                {
                    const auto x = (float) (1.e-5 * std::sin (MathConstants<double>::twoPi * i * hz / rate));
                    audio.setSample (0, i, x);
                    audio.setSample (1, i, x);
                }
                const float before = audio.getRMSLevel (0, rate / 4, rate / 4);
                checkAudio (p, audio);
                const float after = audio.getRMSLevel (0, rate / 4, rate / 4);
                const auto predicted = graph.db (hz, EqResponse::View::total, nullptr, column++);
                worst = std::max (worst, std::abs (20. * std::log10 (after / before) - predicted));
            }
        }
    }
    require (worst < .01, "Nylon EQ graph diverged from the actual return");
    std::cout << "PASS Both mode presets and 90 small-signal Sheep EQ points. Max error " << worst << " dB\n";

    // Both dry routes have the same time reference, including the period
    // when the dormant amp needs to refill its lookahead.
    p.setValue (modelOn, 0);
    p.setValue (ampOn, 0);
    p.setValue (cabOn, 0);
    p.setValue (shapeOn, 0);
    p.setValue (pitchOn, 0);
    p.prepareToPlay (48000, 64);
    Samples block (2, 64);
    const int latency = p.getLatencySamples();
    auto sample = [] (int i) { return i < 0 ? 0.f : .12f * std::sin (.027f * i); };
    for (int b = 0; b < 400; ++b)
    {
        if (b % 65 == 0 || b % 65 == 3 || b % 65 == 9) p.setValue (voiceMode, p.isSheep() ? 0.f : 1.f);
        for (int i = 0; i < 64; ++i)
            for (int ch = 0; ch < 2; ++ch) block.setSample (ch, i, sample (b * 64 + i));
        checkAudio (p, block);
        require (p.getLatencySamples() == latency, "Mode changed latency");
        for (int i = 0; i < 64; ++i)
            for (int ch = 0; ch < 2; ++ch)
                require (std::abs (block.getSample (ch, i) - sample (b * 64 + i - latency)) < 1.e-6f,
                         "Mode change dropped or repeated dry samples");
    }
    p.setValue (voiceMode, 1);
    p.setValue (verbOn, 1);
    p.setValue (verbMix, .54f);
    p.reset();
    feedTone (p, 1, .09f, 220);
    block.clear();
    checkAudio (p, block);
    require (block.getMagnitude (0, 64) > .0001f, "Missing reverb tail");
    p.setValue (voiceMode, 0);
    feedTone (p, 1, 0, 220);
    p.setValue (voiceMode, 1);
    for (int i = 0; i < 100; ++i)
    {
        block.clear();
        checkAudio (p, block);
        require (block.getMagnitude (0, 64) < 1.e-6f, "Stale reverb when returning to Sheep");
    }
    std::cout << "PASS Aligned mode changes, rapid reversals and silent reactivation\n";
}

void checkHiddenCapture()
{
    struct Listener final : AudioProcessorListener
    {
        int changes = 0;
        void audioProcessorParameterChanged (AudioProcessor*, int, float) override {}
        void audioProcessorChanged (AudioProcessor*, const ChangeDetails& details) override
        {
            if (details.nonParameterStateChanged) ++changes;
        }
    } listener;
    AudioProcessor::setTypeOfNextNewPlugin (AudioProcessor::wrapperType_VST3);
    auto plugin = std::make_unique<AmpProcessor>();
    AudioProcessor::setTypeOfNextNewPlugin (AudioProcessor::wrapperType_Undefined);
    plugin->prepareToPlay (48000, 512);
    std::unique_ptr<AudioProcessorEditor> editor (plugin->createEditor());
    auto* panel = editor->getChildComponent (0);
    auto& feed = plugin->engine.outputFeed;
    panel->setVisible (false);
    for (int i = 0; i < 60 && feed.enabled.load(); ++i)
        MessageManager::getInstance()->runDispatchLoopUntil (20);
    require (! feed.enabled.load(), "Hidden editor still requesting spectrum audio");
    plugin->addListener (&listener);
    plugin->learnTone();
    feedTone (*plugin, 5, .1f, 110);
    for (int i = 0; i < 60 && listener.changes == 0; ++i)
        MessageManager::getInstance()->runDispatchLoopUntil (20);
    require (listener.changes == 1 && plugin->engine.capture.readProfile().learned,
             "Hidden editor lost learned profile notification");
    panel->setVisible (true);
    for (int i = 0; i < 60 && ! feed.enabled.load(); ++i)
        MessageManager::getInstance()->runDispatchLoopUntil (20);
    plugin->removeListener (&listener);
    require (feed.enabled.load() && listener.changes == 1, "Resume duplicated or lost capture state");
}

void checkEditor()
{
    checkHiddenCapture();
    auto plugin = std::make_unique<AmpProcessor>();
    plugin->prepareToPlay (48000, 128);
    std::unique_ptr<AudioProcessorEditor> editor (plugin->createEditor());
    editor->setVisible (true);
    auto* panel = editor->getChildComponent (0);
    std::array<bool, controlCount> checked {};
    auto verifyPage = [&] (const String& tab, int visible)
    {
        findButton (*panel, tab).onClick();
        int count = 0;
        for (auto* child : panel->getChildren())
            if (child->isVisible() && dynamic_cast<Slider*> (child) != nullptr) ++count;
        require (count == visible, "Stacked or missing controls on " + tab);
        for (size_t i = 0; i < checked.size(); ++i)
        {
            auto* view = panel->findChildWithID (controls[i].id);
            if (! checked[i] && view != nullptr && view->isVisible() && view->isEnabled())
            {
                exerciseControl (*plugin, *view, (int) i);
                checked[i] = true;
            }
        }
    };
    auto checkView = [&] (const String& visible)
    {
        for (const String& name : StringArray { "Spectrum", "EQ", "Profiles" })
            require (findButton (*panel, name).getToggleState() == (name == visible), "Expected " + visible);
        require (plugin->engine.outputFeed.enabled.load() == (visible == "Spectrum"), "Wrong analyzer state");
    };
    checkView ("Spectrum");
    require (panel->findChildWithID ("cab_power")->getY() > panel->findChildWithID ("amp_drive")->getBottom()
             && panel->findChildWithID ("hi_cut")->getBottom() < findButton (*panel, "WARM").getY()
             && panel->findChildWithID ("low_dirt")->getBottom() < panel->findChildWithID ("input_gain")->getY(),
             "CAB IR must sit between Drive and WARM");
    for (int width : { 832, 1280, 1920 })
    {
        editor->setSize (width, roundToInt (838.f * width / 1280.f));
        auto componentAt = [&] (int x, int y)
        {
            return editor->getComponentAt (editor->getLocalPoint (panel, Point<int> (x, y)));
        };
        auto* driveView = panel->findChildWithID ("amp_drive");
        require (componentAt (151, 225) != driveView && componentAt (440, 240) != driveView
                 && componentAt (389, 115) == &findButton (*panel, "Spectrum")
                 && componentAt (318, 380) == driveView, "Scaled Drive or graph hit region");
    }
    verifyPage ("WARM", 12);
    auto* band = panel->findChildWithID ("warm_display");
    require (band && band->isVisible(), "Missing WARM graph");
    for (int id : { warmA, warmB, warmDepth })
    {
        const float original = plugin->params[(size_t) id]->getValue();
        const juce::Point<float> start (id == warmDepth ? band->getWidth() * .5f : 20 + original * (band->getWidth() - 40), 90);
        const auto now = Time::getCurrentTime();
        const MouseEvent down (Desktop::getInstance().getMainMouseSource(), start, ModifierKeys::leftButtonModifier,
                               0, 0, 0, 0, 0, band, band, now, start, now, 1, false);
        band->mouseDown (down);
        band->mouseDrag (down.withNewPosition (start.translated (30, -30)));
        band->mouseUp (down);
        require (plugin->params[(size_t) id]->getValue() > original, "WARM graph drag failed");
        plugin->setValue (id, original);
    }
    verifyPage ("Profiles", 11);
    require (! band->isVisible(), "WARM graph overlapped profiles");
    findButton (*panel, "Spectrum").onClick();
    checkView ("Spectrum");
    require (! plugin->editDI.load(), "Reference page not selected");
    TemporaryFile cab (".wav");
    writeImpulse (cab.getFile());
    auto& drop = dynamic_cast<FileDragAndDropTarget&> (*editor);
    const auto centre = editor->getLocalPoint (panel, panel->findChildWithID ("cab_power")->getBounds().getCentre());
    drop.filesDropped ({ cab.getFile().getFullPathName() }, centre.x, centre.y);
    require (plugin->cabName() == cab.getFile().getFileNameWithoutExtension(), "CAB IR drop routed to reference");
    plugin->resetCab();
    findButton (*panel, "WARM").onClick();
    const auto warmDrop = editor->getLocalPoint (panel, band->getBounds().getCentre());
    drop.filesDropped ({ cab.getFile().getFullPathName() }, warmDrop.x, warmDrop.y);
    require (plugin->cabName().isEmpty(), "Drop on WARM replaced cabinet");
    findButton (*panel, "Profiles").onClick();
    findButton (*panel, "Spectrum").onClick();
    checkReference (*plugin, *editor);
    checked[referenceOn] = true;
    checkView ("Spectrum");
    findButton (*panel, "EQ").onClick();
    verifyPage ("DI Profile", 11);
    checkView ("EQ");
    require (plugin->editDI.load(), "DI profile not selected");
    findButton (*panel, "Profiles").onClick();
    checkView ("Profiles");
    auto& learn = findButton (*panel, "Learn tone");
    auto& capture = plugin->engine.capture;
    ToneCurve custom {};
    custom[3] = -2.5f;
    capture.setCurve (custom, true);
    const auto original = plugin->profileName();
    learn.onClick();
    const auto cancelled = capture.request.load();
    require (cancelled != 0, "Learning did not arm");
    learn.onClick();
    require (capture.request.load() == 0 && capture.readProfile().curve == custom, "Cancel erased the tone");
    learn.onClick();
    capture.tryReport (cancelled, 1, ToneCurve { 1.f });
    require (capture.request.load() != 0, "Stale learning result replaced the new take");
    plugin->reset();
    feedTone (*plugin, 5, 0, 110);
    require (capture.tooQuiet.load() && capture.readProfile().enabled && capture.readProfile().curve == custom
             && plugin->profileName() == original, "Silent take replaced the loaded tone");
    learn.onClick();
    feedTone (*plugin, 1, .1f, 110);
    require (capture.progress.load() > 0, "Capture did not run");
    learn.onClick();
    require (capture.readProfile().curve == custom && capture.progress.load() == 0, "Mid-take cancel lost the tone");
    plugin->clearTone();
    require (! capture.readProfile().enabled, "Explicit clear did not remove the curve");
    std::cout << "PASS Learning cancel before playback and mid-take, silent take and explicit clear\n";
    verifyPage ("PITCH", 12);
    checkView ("Profiles");
    verifyPage ("SHAPE", 13);
    checkView ("Profiles");
    auto selectVoice = [&] (int mode)
    {
        auto* choices = panel->findChildWithID ("voice_mode");
        auto* button = dynamic_cast<Button*> (choices->getChildComponent (mode));
        require (button != nullptr, "Missing mode button");
        button->onClick();
        require (plugin->isSheep() == (mode == 1), "Voice selector did not change the audio parameter");
    };
    selectVoice (1);
    checkView ("Spectrum");
    require (! panel->findChildWithID ("amp_drive")->isVisible()
             && ! panel->findChildWithID ("cab_power")->isVisible()
             && ! findButton (*panel, "Profiles").isVisible()
             && panel->findChildWithID ("sheep_nylon")->isVisible(), "Sheep layout");
    int previousY = -1;
    for (const auto& item : { std::pair { "COMP", compOn }, std::pair { "CHORUS", chorusOn },
                               std::pair { "REVERB", verbOn } })
    {
        const auto y = findButton (*panel, item.first).getY();
        require (y > previousY && panel->findChildWithID (controls[item.second].id)->getY() == y,
                 "Sheep effect order or power switch");
        previousY = y;
        verifyPage (item.first, 15);
        for (int i = 1; i <= 5; ++i)
            require (panel->findChildWithID (controls[item.second + i].id)->isVisible(), "Wrong Sheep controls");
    }
    findButton (*panel, "CHORUS").onClick();
    findButton (*panel, "EQ").onClick();
    plugin->setValue (drive, .67f);
    plugin->setValue (nylon, .42f);
    findButton (*panel, "Reset").onClick();
    require (plugin->isSheep() && plugin->params[drive]->getValue() == .67f
             && plugin->params[nylon]->getValue() == controls[nylon].initial, "Reset crossed modes");
    selectVoice (0);
    require (panel->findChildWithID ("low_dirt")->isVisible() && findButton (*panel, "Profiles").isVisible(),
             "Lost Worm page or Profiles");
    checkView ("EQ");
    selectVoice (1);
    require (panel->findChildWithID ("chorus_mix")->isVisible(), "Lost Sheep page");
    selectVoice (0);
    for (size_t i = 0; i < checked.size(); ++i)
        require (i == bypass || checked[i], "Unreachable control " + String (controls[i].name));
    std::cout << "PASS All 68 editor controls, mode switching, drags, toggles and resets\n";
    findButton (*panel, "Auto gain").onClick();
    feedTone (*plugin, 3, .125f, 110);
    MessageManager::getInstance()->runDispatchLoopUntil (100);
    require (std::abs (physical (input, plugin->params[input]->getValue()) - 6.1f) < .01f, "Auto gain not applied");
    findButton (*panel, "Reset").onClick();
    findButton (*panel, "Spectrum").onClick();
    checkToneFaders (*plugin, *panel);
    for (int id : { low, mid, high, presence }) plugin->setValue (id, .1f);
    findButton (*panel, "Noon").onClick();
    for (int id : { low, mid, high, presence })
        require (plugin->params[(size_t) id]->getValue() == .5f, "Noon reset");
    require (plugin->engine.outputFeed.fifo.getNumReady() > 0, "Missing spectrum audio");
    plugin->setValue (voiceMode, 1);
    MemoryBlock saved;
    plugin->getStateInformation (saved);
    plugin->setValue (voiceMode, 0);
    // Older projects could store a graph selection. A new editor should
    // always start in Spectrum, including after a .settings restore.
    auto legacy = ValueTree::readFromData (saved.getData(), saved.getSize());
    legacy.setProperty ("graphView", 0, nullptr);
    MemoryOutputStream state;
    legacy.writeToStream (state);
    findButton (*panel, "EQ").onClick();
    plugin->setStateInformation (state.getData(), (int) state.getDataSize());
    require (plugin->isSheep() && panel->findChildWithID ("sheep_nylon")->isVisible(), "Sheep lost on recall");
    checkView ("EQ");
    editor.reset();
    editor.reset (plugin->createEditor());
    panel = editor->getChildComponent (0);
    checkView ("Spectrum");
    auto outputLayout = plugin->getBusesLayout();
    outputLayout.getChannelSet (true, 0) = AudioChannelSet::mono();
    for (bool stereoBus : { false, true })
    {
        outputLayout.getChannelSet (false, 0) = stereoBus ? AudioChannelSet::stereo() : AudioChannelSet::mono();
        require (plugin->setBusesLayout (outputLayout), "Mono DI routing");
        plugin->prepareToPlay (48000, 64);
        MessageManager::getInstance()->runDispatchLoopUntil (100);
        for (int id : { doubleOn, spread, sheepDouble, sheepSpread, verbWidth, chorusWidth })
            require (panel->findChildWithID (controls[(size_t) id].id)->isEnabled() == stereoBus,
                     "Double controls did not follow the output bus");
    }
    editor.reset();
    require (! plugin->engine.outputFeed.enabled.load(), "Spectrum running with editor closed");
    std::cout << "PASS CAB placement, independent graph tabs, Spectrum on reopen and voice recall\n";
}

// Produce an actual learned preset for the host-side DI comparisons.
void learnPreset (const File& di, const File& destination, const File& reference = {}, const File& preset = {})
{
    AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<AudioFormatReader> reader (formats.createReaderFor (di));
    require (reader && reader->sampleRate == 48000 && reader->lengthInSamples >= 240000,
             "Expected at least five seconds of 48 kHz DI");
    auto app = std::make_unique<AmpProcessor>();
    app->prepareToPlay (48000, 480);
    if (preset != File()) require (app->openPreset (preset), "Could not open source preset");
    std::unique_ptr<AudioProcessorEditor> editor (app->createEditor());
    auto* panel = editor->getChildComponent (0);
    findButton (*panel, "Profiles").onClick();
    if (reference == File())
    {
        findButton (*panel, "DI Profile").onClick();
        findButton (*panel, "Learn tone").onClick();
    }
    else
    {
        dropReference (*app, *editor, reference);
        findButton (*panel, "Capture 5 s").onClick();
    }
    Samples block (2, 480);
    for (int i = 0; i < 240000; i += 480)
    {
        require (reader->read (&block, 0, 480, i, true, false), "Cannot read DI");
        block.copyFrom (1, 0, block, 0, 0, 480);
        checkAudio (*app, block);
    }
    auto& capture = reference == File() ? app->engine.capture : app->engine.reference;
    require (capture.readProfile().enabled && capture.readProfile().learned, "Profile learning failed");
    const auto curve = capture.readProfile().curve;
    require (app->savePreset (destination), "Cannot save .worm");
    app->restoreDefaults();
    require (app->openPreset (destination) && capture.readProfile().enabled && capture.readProfile().curve == curve,
             "Profile lost on .worm recall");
    std::cout << "PASS Guitar learning and .worm recall\n";
}

void panelPreview (const File& path, int argc, char** argv)
{
    AudioProcessor::setTypeOfNextNewPlugin (AudioProcessor::wrapperType_Standalone);
    auto app = std::make_unique<AmpProcessor>();
    AudioProcessor::setTypeOfNextNewPlugin (AudioProcessor::wrapperType_Undefined);
    app->prepareToPlay (48000, 128);
    if (argc >= 5 && String (argv[4]).equalsIgnoreCase ("sheep")) app->setValue (voiceMode, 1.f);
    if (argc >= 4)
    {
        const int id = app->isSheep() ? nylon : drive;
        app->setValue (id, normalise (id, String (argv[3]).getFloatValue()));
    }
    if (argc >= 7 && String (argv[6]) != "-")
    {
        const auto library = File::getSpecialLocation (File::userDocumentsDirectory).getChildFile ("Blessed/Presets");
        const auto preset = library.getChildFile (argv[6]);
        require (app->openPreset (preset), "Cannot open preview preset");
        std::cout << app->presetName() << "  |  " << app->profileName() << "  |  " << preset.getFullPathName() << '\n';
    }
    std::unique_ptr<AudioProcessorEditor> editor (app->createEditor());
    if (argc >= 8)
    {
        auto& panel = *editor->getChildComponent (0);
        const String mode (argv[7]);
        if (mode.contains ("eq")) findButton (panel, "EQ").onClick();
        if (mode.startsWith ("comp"))
        {
            app->setValue (compOn, 1.f);
            findButton (panel, "COMP").onClick();
        }
        if (mode.startsWith ("chorus"))
        {
            app->setValue (chorusOn, 1.f);
            findButton (panel, "CHORUS").onClick();
        }
        if (mode == "match" || mode == "di")
        {
            findButton (panel, "Profiles").onClick();
        }
        if (mode == "di") findButton (panel, "DI Profile").onClick();
        if (mode == "warm")
        {
            app->setValue (warmOn, 1.f);
            app->setValue (warmDepth, .65f);
            findButton (panel, "WARM").onClick();
        }
        if (mode == "pitch") findButton (panel, "PITCH").onClick();
    }
    if (argc >= 6)
    {
        AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<AudioFormatReader> inputFile (formats.createReaderFor (File::getCurrentWorkingDirectory().getChildFile (argv[5])));
        require (inputFile != nullptr && inputFile->sampleRate == 48000, "Expected 48 kHz DI");
        Samples audio (2, 1600);
        for (int frame = 0; frame < 112; ++frame)
        {
            inputFile->read (&audio, 0, 1600, (int64) frame * 1600, true, true);
            checkAudio (*app, audio);
            MessageManager::getInstance()->runDispatchLoopUntil (34);
        }
    }
    editor->setSize (1280, 838);
    auto image = editor->createComponentSnapshot (editor->getLocalBounds(), true, argc >= 6 ? 2.f : 1.f);
    MemoryOutputStream bytes;
    require (PNGImageFormat().writeImageToStream (image, bytes), "Panel rendering failed");
    require (path.replaceWithData (bytes.getData(), bytes.getDataSize()), "Panel write failed");
}
}

int main (int argc, char** argv)
{
    try
    {
        juce::ScopedJuceInitialiser_GUI init;
        if (argc == 2 && (juce::String (argv[1]) == "--callback-probe" || juce::String (argv[1]) == "--callback-noise"))
        {
            fjord::probe::run (juce::String (argv[1]) == "--callback-noise");
            return 0;
        }
        if (argc == 3 && juce::String (argv[1]) == "--presets")
        {
            checkFactoryPresets (juce::File::getCurrentWorkingDirectory().getChildFile (argv[2]));
            return 0;
        }
        if (argc == 6 && juce::String (argv[1]) == "--match")
        {
            auto cwd = juce::File::getCurrentWorkingDirectory();
            learnPreset (cwd.getChildFile (argv[2]), cwd.getChildFile (argv[5]),
                         cwd.getChildFile (argv[3]), cwd.getChildFile (argv[4]));
            return 0;
        }
        if (argc == 4 && juce::String (argv[1]) == "--learn")
        {
            auto cwd = juce::File::getCurrentWorkingDirectory();
            learnPreset (cwd.getChildFile (argv[2]), cwd.getChildFile (argv[3]));
            return 0;
        }
        if (argc >= 3 && juce::String (argv[1]) == "--preview")
        {
            panelPreview (juce::File::getCurrentWorkingDirectory().getChildFile (argv[2]), argc, argv);
            return 0;
        }
        if (argc > 1 && juce::String (argv[1]) == "--amp-cycle")
        {
            for (int rate : { 48000, 96000 })
                for (int frames : { 32, 64 })
                    for (int shift : { 0, -5 }) benchmark (rate, frames, shift, 2, true);
            return 0;
        }
        if (argc == 2 && juce::String (argv[1]) == "--warm-benchmark")
        {
            for (int rate : { 48000, 96000 })
                for (bool enable : { false, true })
                    benchmark (rate, 64, 0, 2, true, false, false, enable);
            return 0;
        }
        if (argc > 1 && juce::String (argv[1]) == "--benchmark")
        {
            for (int rate : { 48000, 96000 })
                for (int shift : { 0, -5, 24 }) benchmark (rate, 128, shift);
            for (int blockSize : { 256, 512 }) benchmark (96000, blockSize, -5);
            benchmark (48000, 128, 0, 1);
            benchmark (48000, 64, -5);
            for (int rate : { 48000, 96000 })
                for (int shift : { -5, 7, 24 })
                    benchmark (rate, 32, shift, 2, true);
            for (int shift : { 0, -5 }) benchmark (48000, 128, shift, 2, true);
            for (bool doubling : { false, true }) benchmark (48000, 64, 0, 2, true, doubling);
            for (bool single : { false, true }) benchmark (48000, 64, 0, 2, single, false, true);
            return 0;
        }
        checkSharedCalibration();
        auto plugin = std::make_unique<fjord::AmpProcessor>();
        require (plugin->getParameters().size() == controlCount && warmOn == 65 && controlCount == 69, "Missing host parameters");
        for (int order : { 8, 9, 10, 11, 12 }) checkRealFFT (order, 1 << order);
        for (int length : { 0, 64, 128, 129 }) checkRealFFT (9, length);
        checkAmpConvolution();
        checkAmpTailSchedule();
        checkStereoAmpSplit();
        checkAnalysis (*plugin);
        checkWarmBand();
        checkState (*plugin);
        checkLocalPresets (*plugin);
        checkLatency (*plugin);
        checkSampleRateLevels (*plugin);
        fjord::PitchBoundTest::run();
        checkPitch (*plugin);
        checkLiveControls (*plugin);
        checkReactivation (*plugin);
        checkDeviceMemory();
        checkGuitarInputs();
        checkMonitoring();
        PitchSearchTest::check();
        checkLivePitch();
        checkHostedMonitoring();
        checkDouble();
        checkCabinetTail();
        checkSteps();
        checkResponse();
        checkAmpStages();
        checkSpectrumScale();
        checkDuplicatedGuitar();
        checkSheep();
        checkEditor();
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "FAILED " << error.what() << '\n';
        return 1;
    }
}
