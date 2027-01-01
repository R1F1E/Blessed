#pragma once

#include <array>

namespace fjord
{
// Three capacitor branches: treble, bass and mid. State voltages are local
// to each channel and amp. The control trajectory is shared by all of them.
class AmpTone
{
    using Vector = std::array<double, 3>;
    struct Network
    {
        std::array<Vector, 3> update {};
        Vector output {};
        bool neutral = false;
        void advance (Vector& state, const Vector& voltage) const noexcept;
    };

    struct StackState
    {
        Vector reference {}, actual {};
        bool linked = true;
    };

public:
    struct Channel
    {
        StackState loading, stack;
        double feedback = 0, envelope = 0;
    };

    struct Frame
    {
        Network circuit;
        double feedbackGain = 0, pole = 0;
    };

    struct Block
    {
        const Frame* frames;
        int stride;
        const Frame& operator[] (int index) const noexcept { return frames[index * stride]; }
    };

    void prepare (double sampleRate);
    void set (float bass, float mid, float treble, float presence, bool immediate);
    Block render (Frame* scratch, int count) noexcept;
    bool linkedAtNoon (const Channel& ch, Block block) const noexcept
    {
        return block.stride == 0 && block[0].circuit.neutral && ch.loading.linked && ch.stack.linked;
    }
    void trackNoon (Channel&, float input, float clipped) const noexcept;
    float beforeClip (Channel&, const Frame&, float sample) const noexcept;
    float afterClip (Channel&, const Frame&, float sample) const noexcept;
    float powerStage (Channel&, const Frame&, float sample) const noexcept;
    double smallSignalGain (double frequencyHz) const noexcept;

private:
    const Frame& next() noexcept;
    Network solve (double bass, double mid, double treble) const;
    double correction (StackState&, const Network&, double sample) const noexcept;
    static double dot (const Vector&, const Vector&) noexcept;

    double rate = 48000, referenceGain = 1, attack = 0, release = 0;
    static constexpr double bleed = .012, loadFraction = .46;
    Network reference;
    Frame from, current, target;
    int remaining = 0, ramp = 0;
};
}
