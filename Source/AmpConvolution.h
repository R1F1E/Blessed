#pragma once
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <memory>
#include <vector>

namespace fjord
{
// The amp has fixed mono responses, with three of them driven by exactly
// the same post-clip signal. Share each channel's input transform and delay
// line across those outputs. User-loaded stereo IRs use JUCE's live loader.
class AmpConvolution
{
    using Buffer = juce::AudioBuffer<float>;

public:
   #if JUCE_MAC
    AmpConvolution();
    ~AmpConvolution();
   #endif
    static constexpr int block = 128;
    void prepare (double sourceRate, const juce::dsp::ProcessSpec&, std::initializer_list<const Buffer*> filters);
    void prepareLike (const AmpConvolution& source);
    void reset();
    void splitStereo();
    void process (const Buffer& input, int count, int channels, std::initializer_list<Buffer*> outputs,
                  bool mirrorHistory = false);

private:
    static constexpr int order = 9, size = 1 << order, bins = size / 2;
    static constexpr int partition = size - block;
    static_assert (partition % block == 0);

    struct Spectrum
    {
        alignas (32) std::array<float, bins> real, imag;
        float nyquist;
        void addProduct (const Spectrum& base, const Spectrum& input, const Spectrum& filter);
    };

    struct Return
    {
        // Read one tail while assembling the following block in the other.
        std::array<Spectrum, 2> tails {};
        std::array<float, partition> overlap {};
    };

    struct Channel
    {
        std::array<float, block> pending {};
        std::vector<Spectrum> history;
        std::vector<Return> returns;
        size_t current = 0, validBlocks = 0, activeTail = 0;
        int pendingCount = 0, flushFrames = 0;
    };

    void prepareChannels (size_t channels);
    void forward (const float* input, int count, Spectrum& result);
    void inverse (Spectrum& data, int start, int end);

   #if JUCE_MAC
    struct MacFFT;
    std::unique_ptr<MacFFT> fft;
    std::array<float, size> work {};
   #else
    juce::dsp::FFT fft { order };
    std::array<float, 2 * size> work {};
   #endif
    // Shared only at prepare time. History and scratch never leave this instance.
    using Kernels = std::vector<std::vector<Spectrum>>;
    std::shared_ptr<const Kernels> kernels;
    std::vector<Channel> lanes;
};
}
