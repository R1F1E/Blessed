// JUCE's FFT engine registry lives in this translation unit. Accelerate
// the real transforms used by the amp, pitch detector and spectrum.
#include <juce_dsp/juce_dsp.cpp>

#if JUCE_INTEL && JUCE_64BIT
#include <cstring>
#include <emmintrin.h>

#include "WormSIMD.h"

namespace
{
using namespace juce::dsp;

// Keep JUCE's radix order and twiddle values. The two Stockham buffers
// belong to the call, so concurrent processing needs no shared scratch.
template <int order>
class RealFFT final : public FFT::Instance
{
    static constexpr int size = 1 << order;
    static constexpr int firstLength = (order % 2 == 0) ? 4 : 2;
    static constexpr int nextLength = 4 * firstLength;
    static constexpr int wideWeights = (size - nextLength) / (3 * 8);

    template <typename Vector>
    struct Packet
    {
        Vector real, imag;
    };

    template <typename Group>
    struct Weights
    {
        Group first, second, third;
    };

    using Four = Packet<__m128>;
    using Roots = Weights<Four>;

    static __m128 plus (__m128 a, __m128 b) noexcept { return _mm_add_ps (a, b); }
    static __m128 minus (__m128 a, __m128 b) noexcept { return _mm_sub_ps (a, b); }
    static __m128 product (__m128 a, __m128 b) noexcept { return _mm_mul_ps (a, b); }

   #if BLESSED_AVX2
    using Eight = Packet<__m256>;
    static __forceinline __m256 plus (__m256 a, __m256 b) noexcept { return _mm256_add_ps (a, b); }
    static __forceinline __m256 minus (__m256 a, __m256 b) noexcept { return _mm256_sub_ps (a, b); }
    static __forceinline __m256 product (__m256 a, __m256 b) noexcept { return _mm256_mul_ps (a, b); }

    static Eight join (const Four& a, const Four& b) noexcept
    {
        return { _mm256_set_m128 (b.real, a.real), _mm256_set_m128 (b.imag, a.imag) };
    }
   #endif

    struct Plan
    {
        explicit Plan (const FFTFallback::FFTConfig& config)
            : cosPiOverFour (config.twiddleTable[size / 8].real())
        {
            auto* next = stages;
            for (int length = firstLength; length < size; length *= 4)
            {
                for (int offset = 0; offset < length; offset += 4)
                {
                    auto roots = [&] (int power)
                    {
                        alignas (16) float real[4], imag[4];
                        for (int lane = 0; lane < 4; ++lane)
                        {
                            const int bin = (offset + lane) % length;
                            const auto w = config.twiddleTable[power * bin * (size / (4 * length))];
                            real[lane] = w.real();
                            imag[lane] = w.imag();
                        }
                        return Four { _mm_load_ps (real), _mm_load_ps (imag) };
                    };
                    *next++ = { roots (1), roots (2), roots (3) };
                }
            }
        }

        const float cosPiOverFour;
        Roots stages[1 + 2 * wideWeights];
    };

   #if BLESSED_AVX2
    // Every stage after the first can fill a wide register.
    // Reuse the exact JUCE roots, packing adjacent groups just once.
    struct WidePlan
    {
        explicit WidePlan (const Plan& plan)
        {
            for (size_t i = 0; i < std::size (stages); ++i)
            {
                const auto& a = plan.stages[1 + 2 * i];
                const auto& b = plan.stages[2 + 2 * i];
                stages[i] = { join (a.first, b.first), join (a.second, b.second), join (a.third, b.third) };
            }
        }
        Weights<Eight> stages[wideWeights];
    };
   #endif

    template <typename Group>
    static inline Group multiply (const Group& a, const Group& b) noexcept
    {
        return { minus (product (a.real, b.real), product (a.imag, b.imag)),
                 plus (product (a.real, b.imag), product (a.imag, b.real)) };
    }

    template <typename Group>
    static inline Group add (const Group& a, const Group& b) noexcept
    {
        return { plus (a.real, b.real), plus (a.imag, b.imag) };
    }

    template <typename Group>
    static inline Group subtract (const Group& a, const Group& b) noexcept
    {
        return { minus (a.real, b.real), minus (a.imag, b.imag) };
    }

    // In the first radix-4 pass each register contains two independent
    // two-bin groups. Put their results in the same order as later passes.
    static void splitPairs (Four* out, Four a, Four b) noexcept
    {
        out[0] = { _mm_movelh_ps (a.real, b.real), _mm_movelh_ps (a.imag, b.imag) };
        out[2] = { _mm_movehl_ps (b.real, a.real), _mm_movehl_ps (b.imag, a.imag) };
    }

    // The last pass stores interleaved bins or real samples directly. Earlier
    // passes exchange packed groups without a format conversion.
    template <size_t length, bool inverse, typename Group, typename Output>
    static void pass (const Group* input, Output* out, const Weights<Group>* weights) noexcept
    {
        constexpr size_t lanes = sizeof (Group) / (2 * sizeof (float));
        constexpr size_t quarter = size / (4 * lanes);
        constexpr size_t width = length / lanes;
        for (size_t i = 0; i < quarter; ++i)
        {
            const auto& w = weights[(lanes * i % length) / lanes];
            const auto& a = input[i];
            const auto b = multiply (input[i + quarter], w.first);
            const auto c = multiply (input[i + 2 * quarter], w.second);
            const auto d = multiply (input[i + 3 * quarter], w.third);
            const auto even = add (a, c);
            const auto odd = add (b, d);
            const auto diagonal = subtract (a, c);
            const auto cross = inverse ? subtract (d, b) : subtract (b, d);
            const Group first { plus (diagonal.real, cross.imag), minus (diagonal.imag, cross.real) };
            const Group third { minus (diagonal.real, cross.imag), plus (diagonal.imag, cross.real) };

            if constexpr (length == 2)
            {
                splitPairs (out + 4 * i, add (even, odd), first);
                splitPairs (out + 4 * i + 1, subtract (even, odd), third);
            }
            else if constexpr (length == size / 4)
            {
                auto store = [out] (size_t index, const Group& value)
                {
                   #if BLESSED_AVX2
                    if constexpr (std::is_same_v<Group, Eight>)
                    {
                        if constexpr (inverse)
                            _mm256_storeu_ps (out + 8 * index, _mm256_mul_ps (value.real, _mm256_set1_ps (1.f / size)));
                        else
                        {
                            const auto lo = _mm256_unpacklo_ps (value.real, value.imag);
                            const auto hi = _mm256_unpackhi_ps (value.real, value.imag);
                            _mm256_storeu_ps (out + 16 * index, _mm256_permute2f128_ps (lo, hi, 0x20));
                            _mm256_storeu_ps (out + 16 * index + 8, _mm256_permute2f128_ps (lo, hi, 0x31));
                        }
                    }
                    else
                   #endif
                    if constexpr (inverse)
                        _mm_storeu_ps (out + 4 * index, _mm_mul_ps (value.real, _mm_set1_ps (1.f / size)));
                    else
                    {
                        _mm_storeu_ps (out + 8 * index, _mm_unpacklo_ps (value.real, value.imag));
                        _mm_storeu_ps (out + 8 * index + 4, _mm_unpackhi_ps (value.real, value.imag));
                    }
                };
                store (i, add (even, odd));
                store (i + width, first);
                store (i + 2 * width, subtract (even, odd));
                store (i + 3 * width, third);
            }
            else
            {
                const auto base = i / width * (4 * width) + i % width;
                out[base] = add (even, odd);
                out[base + width] = first;
                out[base + 2 * width] = subtract (even, odd);
                out[base + 3 * width] = third;
            }
        }
    }

    static Four loadComplex (const float* data) noexcept
    {
        const auto a = _mm_loadu_ps (data);
        const auto b = _mm_loadu_ps (data + 4);
        return { _mm_shuffle_ps (a, b, _MM_SHUFFLE (2, 0, 2, 0)),
                 _mm_shuffle_ps (a, b, _MM_SHUFFLE (3, 1, 3, 1)) };
    }

    // The inverse input only supplies bins 0..256. Read its conjugate
    // reflection directly in reverse order instead of expanding it in memory.
    static Four reflected (const float* end) noexcept
    {
        const auto hi = _mm_loadu_ps (end - 2);
        const auto lo = _mm_loadu_ps (end - 6);
        const auto re = _mm_shuffle_ps (hi, lo, _MM_SHUFFLE (0, 2, 0, 2));
        const auto im = _mm_shuffle_ps (hi, lo, _MM_SHUFFLE (1, 3, 1, 3));
        return { re, _mm_xor_ps (im, _mm_set1_ps (-0.f)) };
    }

    static bool paddedBlock (const float* data) noexcept
    {
        // Convolution pads its 128 samples to 512. The same FFT is also used
        // by pitch detection and for loading IRs, which may use every sample.
        static constexpr float zeros[size - 128] {};
        return std::memcmp (data + 128, zeros, sizeof (zeros)) == 0;
    }

    static void startPadded (const float* data, Four* out, const Plan& plan) noexcept
    {
        // In each strided 8-point transform only the first two inputs can
        // be nonzero. Thus X[k] = x[0] + x[1] * exp(-i 2pi k/8).
        const float r = plan.cosPiOverFour;
        const auto cosines = _mm_setr_ps (1, r, 0, -r);
        const auto sines = _mm_setr_ps (0, -r, -1, -r);
        for (int i = 0; i < 64; ++i)
        {
            const auto a = _mm_set1_ps (data[i]);
            const auto b = _mm_set1_ps (data[i + 64]);
            const auto re = _mm_mul_ps (b, cosines);
            const auto im = _mm_mul_ps (b, sines);
            out[2 * i] = { _mm_add_ps (a, re), im };
            out[2 * i + 1] = { _mm_sub_ps (a, re), _mm_sub_ps (_mm_setzero_ps(), im) };
        }
    }

    // The power-of-four analysis windows start with four real inputs.
    static void startReal (const float* data, Four* a, Four* b, const Plan& plan) noexcept
    {
        constexpr int stride = size / 4;
        for (int i = 0; i < stride; ++i)
        {
            const auto x = data[i], y = data[i + stride];
            const auto z = data[i + 2 * stride], w = data[i + 3 * stride];
            const auto even = x + z, odd = y + w;
            a[i] = { _mm_setr_ps (even + odd, x - z, even - odd, x - z),
                     _mm_setr_ps (0.f, w - y, 0.f, y - w) };
        }
        pass<4, false> (a, b, plan.stages);
    }

    template <bool inverse>
    static void startFull (const float* data, Four* a, Four* b, const Plan& plan) noexcept
    {
        // Initial radix-2 pass. Interleave even and odd frequencies.
        for (int i = 0; i < size / 2; i += 4)
        {
            const auto x = inverse ? loadComplex (data + 2 * i) : Four { _mm_loadu_ps (data + i), _mm_setzero_ps() };
            const auto y = inverse ? reflected (data + size - 2 * i) : Four { _mm_loadu_ps (data + i + size / 2), _mm_setzero_ps() };
            const auto even = add (x, y);
            const auto odd = subtract (x, y);
            a[i / 2] = { _mm_unpacklo_ps (even.real, odd.real), _mm_unpacklo_ps (even.imag, odd.imag) };
            a[i / 2 + 1] = { _mm_unpackhi_ps (even.real, odd.real), _mm_unpackhi_ps (even.imag, odd.imag) };
        }
        pass<2, inverse>   (a, b, plan.stages);
    }

    template <size_t length, bool inverse, typename Group>
    static void finish (Group* src, Group* dst, float* data, const Weights<Group>* weights) noexcept
    {
        if constexpr (length == size / 4)
            pass<length, inverse> (src, data, weights);
        else
        {
            constexpr size_t lanes = sizeof (Group) / (2 * sizeof (float));
            pass<length, inverse> (src, dst, weights);
            finish<length * 4, inverse> (dst, src, data, weights + length / lanes);
        }
    }

   #if BLESSED_AVX2
    template <bool inverse>
    __declspec(noinline) static void finishWide (const Four* first, float* data, const WidePlan& plan) noexcept
    {
        Eight a[size / 8], b[size / 8];
        for (size_t i = 0; i < std::size (a); ++i)
            a[i] = join (first[2 * i], first[2 * i + 1]);
        finish<nextLength, inverse> (a, b, data, plan.stages);
        _mm256_zeroupper();
    }

    template <bool inverse>
    __declspec(noinline) static const WidePlan& widePlan()
    {
        static const WidePlan plan (sharedPlan<inverse>());
        return plan;
    }

    const WidePlan* wideForward = size <= 2048 && fjord::hasAvx2 ? &widePlan<false>() : nullptr;
    const WidePlan* wideBackward = size == 512 && fjord::hasAvx2 ? &widePlan<true>() : nullptr;
   #endif

    template <bool inverse>
    static bool silent (const float* data) noexcept
    {
        if (data[0] != 0.f) return false;
        if constexpr (inverse)
            if (data[size] != 0.f || data[size + 1] != 0.f) return false;
        auto bits = _mm_setzero_ps();
        for (int i = 0; i < size; i += 4)
            bits = _mm_or_ps (bits, _mm_loadu_ps (data + i));
        // Ignore just the sign of zero.
        const auto magnitude = _mm_slli_epi32 (_mm_castps_si128 (bits), 1);
        return _mm_movemask_epi8 (_mm_cmpeq_epi32 (magnitude, _mm_setzero_si128())) == 0xffff;
    }

    template <bool inverse>
    void transform (float* data, const Plan& plan) const noexcept
    {
        // On a silent cabinet or detector the real transform is exactly
        // zero. The inverse also receives the separate Nyquist bin.
        if (silent<inverse> (data))
        {
            juce::FloatVectorOperations::clear (data, inverse ? size : 2 * size);
            return;
        }
        Four a[size / 4], b[size / 4];
        if constexpr (firstLength == 4)
            startReal (data, a, b, plan);
        else if (! inverse && size == 512 && paddedBlock (data))
            startPadded (data, b, plan);
        else
            startFull<inverse> (data, a, b, plan);
       #if BLESSED_AVX2
        if constexpr (size <= 2048)
            if (const auto* table = inverse ? wideBackward : wideForward)
                return finishWide<inverse> (b, data, *table);
       #endif
        finish<nextLength, inverse> (b, a, data, plan.stages + 1);
    }

    // All the convolvers use identical coefficients. Initialise both tables
    // at construction time and keep one read-only copy across instances.
    template <bool inverse>
    static const Plan& sharedPlan()
    {
        static const Plan plan (FFTFallback::FFTConfig (size, inverse));
        return plan;
    }

    FFTFallback fallback { order };
    const Plan& forward = sharedPlan<false>();
    const Plan* backward = size == 512 ? &sharedPlan<true>() : nullptr;

public:

    void perform (const Complex<float>* input, Complex<float>* output, bool inverse) const noexcept override
    {
        fallback.perform (input, output, inverse);
    }

    void performRealOnlyForwardTransform (float* data, bool) const noexcept override
    {
        transform<false> (data, forward);
    }

    void performRealOnlyInverseTransform (float* data) const noexcept override
    {
        if constexpr (size == 512)
            transform<true> (data, *backward);
        else
            fallback.performRealOnlyInverseTransform (data);
    }
};

struct WormFFT
{
    static constexpr int priority = 0;
    static FFT::Instance* create (int order)
    {
        switch (order)
        {
            case 8:  return new RealFFT<8>();
            case 9:  return new RealFFT<9>();
            case 10: return new RealFFT<10>();
            case 11: return new RealFFT<11>();
            case 12: return new RealFFT<12>();
            default: return nullptr;
        }
    }
};

FFT::EngineImpl<WormFFT> wormFFT;
}
#endif
