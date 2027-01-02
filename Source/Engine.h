#pragma once
#include "Controls.h"
#include "Filters.h"
#include "Sheep.h"
#include "Pitch.h"
#include "AmpTone.h"
#include "AmpConvolution.h"
#include "Doubler.h"
#include "WarmBand.h"
#include <juce_dsp/juce_dsp.h>
#include <atomic>
#include <memory>
#include <vector>

namespace fjord
{
using Samples = juce::AudioBuffer<float>;
using Convolver = juce::dsp::Convolution;

constexpr int chunkSize = AmpConvolution::block;
constexpr int profileBands = 10;
constexpr std::array<float, profileBands> bandHz { 60, 100, 170, 285, 475, 795, 1325, 2210, 3690, 6150 };
using ToneCurve = std::array<float, profileBands>;

// Single producer (audio) and single consumer (editor). A stalled editor may
// drop display frames, but never blocks the host or reads an incomplete frame.
struct SpectrumFeed
{
    static constexpr int capacity = 32768;
    juce::AbstractFifo fifo { capacity };
    Samples samples { 2, capacity };
    std::atomic<bool> enabled { false };
    std::atomic<double> sampleRate { 48000 };
    void push (const Samples& output, int channels);
};

struct MeterData
{
    std::array<std::atomic<float>, 2> in {}, out {};
    std::atomic<float> tuningHz { 0 };
    std::atomic<float> compressionDb { 0 };
    std::atomic<bool> tuner { false };
    std::atomic<bool> rawInputAtLimit { false };
};

// A short raw DI measurement. Only the editor commits the resulting parameter
// gesture, so the audio thread never calls the host's automation interface.
struct InputAdjustment
{
    enum State { idle, start, listening, ready, tooQuiet, atLimit };
    std::atomic<State> state { idle };
    std::atomic<float> adjustedDb { 0 };
    std::atomic<int> remainingTenths { 0 };
    void measure (const Samples&, double rate, bool sumToMono);

private:
    int remaining = 0;
    float peak = 0;
    bool reachedLimit = false;
};

struct ToneCapture
{
    struct Profile
    {
        ToneCurve curve {};
        bool enabled = false, learned = false;
        ToneCurve target {};
        bool hasTarget = false;
    };

    std::atomic<unsigned> request { 0 };
    std::atomic<float> progress { 0 };
    std::atomic<bool> tooQuiet { false };
    std::atomic<unsigned> revision { 0 };

    void begin();
    void cancel();
    void tryCancel();
    void setCurve (const ToneCurve&, bool);
    void setProfile (const Profile&);
    Profile readProfile() const;
    void tryRead (Profile&, unsigned& seen) const;
    void tryReport (unsigned job, float completed, const ToneCurve& energy);
    static ToneCurve correction (const ToneCurve& power);

private:
    mutable juce::SpinLock lock;
    unsigned sequence = 0;
    Profile current;
};

// Apply exactly the same frequency weighting to file references and to
// the live, post-cab signal. Channel powers are added independently.
class ReferenceMeter
{
public:
    void prepare (double sampleRate);
    void reset();
    void addSample (int channel, float sample) noexcept;
    ToneCurve levels() const;
    static ToneCurve correction (const ToneCurve& target, const ToneCurve& measured);
    static juce::Result read (const juce::File&, ToneCurve&, juce::Thread* worker = nullptr);

private:
    struct Band { Biquad first, second; };
    std::array<std::array<Band, profileBands>, 2> filters;
    std::array<double, profileBands> energy {};
    float peak = 0;
    int loudSamples = 0, minimumSamples = 0;
};

using MatchFilters = std::array<Coefficients, profileBands>;
MatchFilters matchFilters (const ToneCurve&, double rate, float depth, float smoothing);

// An abrupt frequency change can turn a biquad's old delay state into a
// large impulse. Run the two fixed filters separately during the handoff.
struct CutFilter
{
    void reset();
    void set (const Coefficients&, int rampSamples);
    bool isActive() const { return remaining > 0 || current.c != Coefficients { 1, 0, 0, 0, 0 }; }
    float tick (float x);

private:
    void startTransition();
    Biquad current, incoming;
    Coefficients requested { 1, 0, 0, 0, 0 };
    int remaining = 0, length = 0;
};

struct PickDetector
{
    void prepare (double sampleRate);
    void reset();
    void setAmount (float amount, double sampleRate);
    float tick (float sample);

private:
    struct Peak { double value; juce::int64 expires; };
    std::vector<Peak> maxima;
    std::vector<double> history;
    Biquad firstHP, secondHP;
    int interval = 0, hold = 0, cursor = 0, head = 0, tail = 0;
    juce::int64 now = 0;
    double recent = 0, prior = 0, release = 0, intensity = 0, reduction = 0;
    double lastPeak = -1, heldTarget = 0;
};

struct VoiceGate
{
    void prepare (double rate);
    void reset();
    void configure (float threshold);
    void process (float input, float& main, float& octave);

private:
    struct Path
    {
        double highPassState = 0;
        float full = 0, treble = 0;
    };

    float highPass (float input, double& state) const;
    float gateGain (float sample, float& envelope, float release) const;
    double feed = 0, feedback = 0, detector = 0;
    float attack = 0, mainRelease = 0, octaveRelease = 0, threshold = 0, thresholdDb = 0;
    Path direct, lower;
};

struct Shaper
{
    void prepare (double sampleRate);
    void configure (float chugAmount, float freq);
    float tick (float x);
    void reset();

private:
    double rate = 48000;
    float amount = 0;
    PickDetector pick;
    Biquad lowpass, highpass;
};

struct OversampledClip
{
    static constexpr int radius = 4;
    static constexpr int taps = 2 * radius + 1;
    void prepare();
    void reset();
    float tick (float input, float gain);

private:
    using Phases = std::array<float, 4>;
    alignas (16) std::array<Phases, taps> interpolate {}, decimate {};
    alignas (16) std::array<Phases, 2 * taps> clipped {};
    std::array<float, 2 * taps> input {};
    int cursor = 0;
};

struct Calibration
{
    enum Filter { pre, postLow, postMid, postHigh, sidechain, cab, loFi, lowDirt, filterCount };
    std::array<float, 101> driveGain {};
    float inputSaturation = 1, ampOutputGain = 1;
    struct Dynamics
    {
        float lowerThreshold = 0, upperThreshold = 0, slope = 0, trim = 0;
        float lowerPower = 0, upperPower = 0, flatGain = 1;
        float gain (float meanSquare) const;
    };
    std::array<Dynamics, 3> dynamics {};
    std::array<std::array<Coefficients, 101>, 2> cuts {};
    std::array<Coefficients, 101> octave {};
    std::array<Samples, filterCount> filters;
    double rate = 48000;
    static std::shared_ptr<const Calibration> shared (double sampleRate);
    void read (double sr, bool includeImpulses = true);
    Coefficients cutFilter (int id, float position, double sampleRate) const;
    void load (Convolver&, int index) const;
};

// The octave return can use an independent copy of the entire nonlinear chain.
class Amplifier
{
public:
    void prepare (const Calibration&, const juce::dsp::ProcessSpec&, const Amplifier* sameModel = nullptr);
    void reset();
    void process (Samples&, int count, const Calibration&, const float* gain, int channels,
                  const AmpTone&, AmpTone::Block);

private:
    struct Band
    {
        Samples audio;
        AmpConvolution detector;
        float meanSquare = 0;
    };
    AmpConvolution pre, crossover;
    std::array<Band, 3> bands;
    std::array<OversampledClip, 2> clippers;
    std::array<AmpTone::Channel, 2> toneChannels;
    bool separateChannels = false;
    float powerSmoothing = 0;
    Samples key;
};

class Engine
{
public:
    Engine();
    enum class Timing { standard, direct, down, up };
    int prepare (double sr, int channels, bool monitor, Timing);
    int publishLatency (Timing);
    int monitoringLatency() const { return monitorSamples.load (std::memory_order_relaxed); }
    void reset();
    void render (Samples& io, const Settings& values, bool hostBypass, bool singleDI, Timing);
    void setCab (Samples&& impulse, double rate);
    void useInternalCab();

    MeterData meters;
    SpectrumFeed outputFeed;
    InputAdjustment inputAdjustment;
    ToneCapture capture, reference;

private:
    struct Voice
    {
        Shaper shape;
        VoiceGate noiseGate;
        PitchTrigger trigger;
        PitchShifter pitch, upward, livePitch;
        CutFilter thickenLP;
        std::array<CutFilter, 2> cuts;
        std::array<ToneSection, profileBands> match, postMatch;
        std::array<float, 11> dirtDelay {};
        std::array<float, 7> octaveDelay {};
        int dirtCursor = 0, octaveCursor = 0;
        std::vector<float> directDelay, ampDelay, lookAhead;
        int directCursor = 0, ampCursor = 0, readIndex = 0;
    };

    void resetWorm();
    void setFilters (const Settings&, bool first);
    void analyse (float x);
    void updateTuner();
    void processChunk (Samples& io, int offset, int count, const Settings&);
    void processWorm (int count, const Settings&);
    void measureInput (int count);
    void processCabinetStage (Convolver&, juce::SmoothedValue<float>&, int count);
    void updateCab();
    std::shared_ptr<const Calibration> calibration;
    juce::dsp::ConvolutionMessageQueue workQueue;
    Amplifier primary, secondary;
    AmpTone toneStack;
    std::array<AmpTone::Frame, chunkSize> toneFrames;
    Doubler doubler;
    WarmBand warm;
    Sheep sheep;
    Convolver cabinet, radio;
    AmpConvolution lowDirt;
    std::array<Voice, 2> voices;
    Samples main, clean, bass, delayed, ampDry, nylonReturn;
    int channelCount = 2, inputVoices = 2;
    double rate = 48000;
    bool monitoring = false;
    struct PitchMix
    {
        float ratio = 1, standardRatio = 1, lower = 0;
        bool parallel = false, started = false, liveUpUnison = false;
    } activePitch;
    juce::SmoothedValue<float> upperGain, octaveGain;
    std::array<float, chunkSize> upperRamp {}, octaveRamp {};
    int latencySamples = 0, liveAdvance = 0, upAdvance = 0;
    struct Mix
    {
        float direct = 0, down = 0, up = 0;
        float standard() const { return std::max (0.f, 1.f - (direct + down + up)); }
    };
    Timing timing = Timing::standard;
    Mix from, target, current;
    void selectTiming (Timing);
    Mix nextMix();
    float delayInput (Voice&, float, Mix);
    std::atomic<int> monitorSamples { 0 };
    juce::SmoothedValue<float> transition;
    std::array<Mix, chunkSize> weights {};
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> driveScale { 1.f };
    juce::SmoothedValue<float> ampMix, cabMix, loFiMix, outputMix, dirtMix;
    juce::SmoothedValue<float> diMix, referenceMix, sheepMix;
    bool runWorm = false, runSheep = false;
    int warmup = 0;
    std::array<float, chunkSize> driveRamp {}, dirtRamp {};
    float inGain = 1, outGain = 1, inputTarget = 1, outputTarget = 1, gainSmoothing = 0;
    bool fresh = true;
    bool previouslyParallel = false;
    Settings previous {};
    ToneCapture::Profile currentTone, currentReference;
    ReferenceMeter referenceMeter;
    unsigned referenceJob = 0, lastReference = 0;
    int referenceLeft = 0;
    unsigned lastCurve = 0, captureJob = 0;
    juce::SpinLock cabLock;
    Samples customIR, queuedIR;
    double irRate = 0, queuedRate = 0;
    std::atomic<bool> cabPending { false };
    static constexpr int captureOrder = 12, captureSize = 1 << captureOrder;
    juce::dsp::FFT analyser { captureOrder };
    std::array<float, captureSize> captureWindow;
    std::array<float, 2 * captureSize> spectrum {};
    int fftIndex = 0, captureLeft = 0;
    float capturePeak = 0;
    ToneCurve energies {};
    std::array<float, 2048> tuneBuffer {};
    std::array<float, 704> tuneCross {}, tuneEnergy {};
    int tuneIndex = 0, decimate = 1, divider = 0;
    float tuneLP = 0;
};
}
