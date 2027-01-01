#include "AmpConvolution.h"
#include "WormSIMD.h"
#if JUCE_MAC
 #include <Accelerate/Accelerate.h>
#endif
#if JUCE_INTEL && JUCE_64BIT
 #include <emmintrin.h>
#endif

namespace fjord
{
#if JUCE_MAC
struct AmpConvolution::MacFFT
{
    FFTSetup plan = vDSP_create_fftsetup (order, kFFTRadix2);
    ~MacFFT() { if (plan != nullptr) vDSP_destroy_fftsetup (plan); }
};

AmpConvolution::AmpConvolution() : fft (std::make_unique<MacFFT>())
{
    if (fft->plan == nullptr) throw std::bad_alloc();
}

AmpConvolution::~AmpConvolution() = default;
#endif

#if BLESSED_AVX2
__declspec(noinline) static void accumulateWide (float* re, float* im, const float* inputRe, const float* inputIm,
                                                const float* filterRe, const float* filterIm, size_t bins) noexcept
{
    for (size_t k = 0; k < bins; k += 8)
    {
        const auto a = _mm256_load_ps (inputRe + k);
        const auto b = _mm256_load_ps (inputIm + k);
        const auto c = _mm256_load_ps (filterRe + k);
        const auto d = _mm256_load_ps (filterIm + k);
        const auto r = _mm256_add_ps (_mm256_load_ps (re + k), _mm256_mul_ps (a, c));
        const auto i = _mm256_add_ps (_mm256_load_ps (im + k), _mm256_mul_ps (a, d));
        _mm256_store_ps (re + k, _mm256_sub_ps (r, _mm256_mul_ps (b, d)));
        _mm256_store_ps (im + k, _mm256_add_ps (i, _mm256_mul_ps (b, c)));
    }
}
#endif

void AmpConvolution::Spectrum::accumulate (const Spectrum& input, const Spectrum& filter)
{
    // Preserve the multiply/add order of the calibrated JUCE convolution.
    // Touch each accumulator once per partition.
    nyquist += input.nyquist * filter.nyquist;
   #if BLESSED_AVX2
    if (hasAvx2)
        return accumulateWide (real.data(), imag.data(), input.real.data(), input.imag.data(),
                               filter.real.data(), filter.imag.data(), bins);
   #endif
   #if JUCE_USE_SIMD
    using Vec = juce::dsp::SIMDRegister<float>;
    for (size_t k = 0; k < bins; k += Vec::size())
    {
        const auto a = Vec::fromRawArray (input.real.data() + k);
        const auto b = Vec::fromRawArray (input.imag.data() + k);
        const auto c = Vec::fromRawArray (filter.real.data() + k);
        const auto d = Vec::fromRawArray (filter.imag.data() + k);
        (Vec::fromRawArray (real.data() + k) + a * c - b * d).copyToRawArray (real.data() + k);
        (Vec::fromRawArray (imag.data() + k) + a * d + b * c).copyToRawArray (imag.data() + k);
    }
   #else
    for (size_t k = 0; k < bins; ++k)
    {
        real[k] = real[k] + input.real[k] * filter.real[k] - input.imag[k] * filter.imag[k];
        imag[k] = imag[k] + input.real[k] * filter.imag[k] + input.imag[k] * filter.real[k];
    }
   #endif
}

void AmpConvolution::forward (const float* input, int count, Spectrum& result)
{
    std::copy_n (input, count, work.begin());
    juce::FloatVectorOperations::clear (work.data() + count, size - count);
   #if JUCE_MAC
    // Match JUCE's interleaved stride for identical vDSP rounding. Unpack
    // only positive frequencies and fold normalisation into the copy.
    DSPSplitComplex split { work.data(), work.data() + 1 };
    vDSP_fft_zrip (fft->plan, &split, 2, order, kFFTDirection_Forward);
    for (size_t i = 0; i < bins; ++i)
    {
        result.real[i] = work[2 * i] * .5f;
        result.imag[i] = work[2 * i + 1] * .5f;
    }
    result.nyquist = result.imag[0];
    result.imag[0] = 0;
   #else
    fft.performRealOnlyForwardTransform (work.data(), false);
    // Use the same conjugate half as JUCE to keep the rounding of the
    // signal entering the next nonlinear stage identical.
   #if JUCE_INTEL && JUCE_64BIT
    for (size_t k = 0; k < bins; k += 4)
    {
        const auto* p = work.data() + 2 * k;
        const auto re = _mm_shuffle_ps (_mm_loadu_ps (p), _mm_loadu_ps (p + 4), _MM_SHUFFLE (2, 0, 2, 0));
        _mm_store_ps (result.real.data() + k, re);
    }
    // The DC bin has no reflected partner. Start the reverse loads at bin 1.
    size_t start = 1;
    for (; start + 4 <= bins; start += 4)
    {
        const auto* p = work.data() + 2 * (size - start - 3);
        const auto im = _mm_shuffle_ps (_mm_loadu_ps (p + 4), _mm_loadu_ps (p), _MM_SHUFFLE (1, 3, 1, 3));
        _mm_storeu_ps (result.imag.data() + start, _mm_xor_ps (im, _mm_set1_ps (-0.f)));
    }
   #else
    for (size_t k = 0; k < bins; ++k)
        result.real[k] = work[2 * k];
    constexpr size_t start = 1;
   #endif
    result.imag[0] = 0;
    for (size_t k = start; k < bins; ++k)
        result.imag[k] = -work[2 * (size - k) + 1];
    result.nyquist = work[size];
   #endif
}

void AmpConvolution::inverse (const Spectrum& data)
{
   #if JUCE_INTEL && JUCE_64BIT
    for (size_t k = 0; k < bins; k += 4)
    {
        const auto re = _mm_load_ps (data.real.data() + k);
        const auto im = _mm_load_ps (data.imag.data() + k);
        _mm_storeu_ps (work.data() + 2 * k, _mm_unpacklo_ps (re, im));
        _mm_storeu_ps (work.data() + 2 * k + 4, _mm_unpackhi_ps (re, im));
    }
   #else
    for (size_t k = 0; k < bins; ++k)
    {
        work[2 * k] = data.real[k];
        work[2 * k + 1] = data.imag[k];
    }
   #endif
   #if JUCE_MAC
    work[1] = data.nyquist;
    DSPSplitComplex split { work.data(), work.data() + 1 };
    vDSP_fft_zrip (fft->plan, &split, 2, order, kFFTDirection_Inverse);
    for (auto& x : work) x /= size;
   #else
    work[size] = data.nyquist;
    work[size + 1] = 0;
    fft.performRealOnlyInverseTransform (work.data());
   #endif
}

void AmpConvolution::prepare (double sourceRate, const juce::dsp::ProcessSpec& spec,
                              std::initializer_list<const Buffer*> filters)
{
    const double ratio = sourceRate / spec.sampleRate;
    auto responses = std::make_shared<Kernels>();
    responses->reserve (filters.size());
    for (auto* filter : filters)
    {
        Buffer resampled;
        if (! juce::approximatelyEqual (sourceRate, spec.sampleRate))
        {
            const int length = std::max (1, juce::roundToInt (filter->getNumSamples() / ratio));
            Buffer original (*filter);
            juce::MemoryAudioSource source (original, false);
            juce::ResamplingAudioSource converter (&source, false, 1);
            converter.setResamplingRatio (ratio);
            converter.prepareToPlay (length, sourceRate);
            resampled.setSize (1, length);
            converter.getNextAudioBlock ({ &resampled, 0, length });
            resampled.applyGain ((float) ratio);
            filter = &resampled;
        }
        const int length = filter->getNumSamples();
        auto& kernel = responses->emplace_back ((size_t) ((length + partition - 1) / partition));
        for (int i = 0; i < length; i += partition)
            forward (filter->getReadPointer (0, i), std::min (length - i, partition), kernel[(size_t) (i / partition)]);
    }
    kernels = std::move (responses);
    prepareChannels (spec.numChannels);
}

void AmpConvolution::prepareLike (const AmpConvolution& source)
{
    kernels = source.kernels;
    prepareChannels (source.lanes.size());
}

void AmpConvolution::prepareChannels (size_t channels)
{
    size_t maxParts = 1;
    for (const auto& kernel : *kernels)
        maxParts = std::max (maxParts, kernel.size());
    lanes.resize (channels);
    for (auto& lane : lanes)
    {
        lane.history.resize (1 + (maxParts - 1) * (partition / block));
        lane.returns.resize (kernels->size());
    }
    reset();
}

void AmpConvolution::reset()
{
    for (auto& lane : lanes)
    {
        // A bypass or routing change may reset us on the audio thread.
        // Invalidate older blocks without clearing a long response in place.
        lane.current = lane.validBlocks = 0;
        lane.pendingCount = lane.flushFrames = 0;
        lane.pending.fill (0.f);
        std::fill (lane.returns.begin(), lane.returns.end(), Return {});
    }
}

void AmpConvolution::splitStereo()
{
    // Completed spectra have already been mirrored. Only the current input
    // and overlap windows need copying, independent of impulse length.
    const auto& left = lanes[0];
    auto& right = lanes[1];
    right.current = left.current;
    right.validBlocks = left.validBlocks;
    right.flushFrames = left.flushFrames;
    right.pendingCount = left.pendingCount;
    right.pending = left.pending;
    std::copy (left.returns.begin(), left.returns.end(), right.returns.begin());
}

void AmpConvolution::process (const Buffer& input, int count, int channels, std::initializer_list<Buffer*> outputs,
                              bool mirrorHistory)
{
    jassert (outputs.size() == kernels->size() && channels <= (int) lanes.size());
    jassert (! mirrorHistory || (channels == 1 && lanes.size() == 2));
    for (int ch = 0; ch < channels; ++ch)
    {
        auto& lane = lanes[(size_t) ch];
        const auto* samples = input.getReadPointer (ch);
        // Wait for the final pending block, all delayed partitions and their
        // overlaps. Even while silent, keep the next onset on the same FFT grid.
        if (! std::all_of (samples, samples + count, [] (float x) { return x == 0.f; }))
            lane.flushFrames = (int) lane.history.size() * block + partition;
        else if (lane.flushFrames > 0)
            lane.flushFrames = std::max (0, lane.flushFrames - count);
        else
        {
            lane.pendingCount = (lane.pendingCount + count) % block;
            lane.validBlocks = 0;
            for (auto* output : outputs) output->clear (ch, 0, count);
            continue;
        }
        int offset = 0;
        while (offset < count)
        {
            const int start = lane.pendingCount;
            const int n = std::min (block - start, count - offset);
            std::copy_n (samples + offset, n, lane.pending.data() + start);
            lane.pendingCount += n;
            auto& now = lane.history[lane.current];
            forward (lane.pending.data(), lane.pendingCount, now);

            for (size_t band = 0; band < kernels->size(); ++band)
            {
                const auto& kernel = (*kernels)[band];
                auto& result = lane.returns[band];
                // Only the first partition depends on the unfinished block.
                // Cache the rest once per 128 input frames even at 32/64 frames.
                if (start == 0)
                {
                    result.tail = {};
                    size_t past = lane.current;
                    const size_t parts = std::min (kernel.size(), 1 + lane.validBlocks / (partition / block));
                    for (size_t part = 1; part < parts; ++part)
                    {
                        past += partition / block;
                        if (past >= lane.history.size()) past -= lane.history.size();
                        result.tail.accumulate (lane.history[past], kernel[part]);
                    }
                }
                auto sum = result.tail;
                sum.accumulate (now, kernel.front());
                inverse (sum);
                auto* out = outputs.begin()[band]->getWritePointer (ch, offset);
                juce::FloatVectorOperations::add (out, work.data() + start, result.overlap.data() + start, n);
                if (lane.pendingCount == block)
                {
                    juce::FloatVectorOperations::add (work.data() + block, result.overlap.data() + block, partition - block);
                    std::copy_n (work.data() + block, partition, result.overlap.begin());
                }
            }
            if (lane.pendingCount == block)
            {
                if (mirrorHistory) lanes[1].history[lane.current] = now;
                lane.pendingCount = 0;
                lane.validBlocks = std::min (lane.validBlocks + 1, lane.history.size() - 1);
                lane.current = lane.current == 0 ? lane.history.size() - 1 : lane.current - 1;
            }
            offset += n;
        }
    }
}
}
