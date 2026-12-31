#pragma once

// MSVC supports per-function AVX intrinsics in a baseline x64 translation
// unit. Let Windows check CPU and OS support before entering those functions.
#if JUCE_WINDOWS && JUCE_MSVC && defined (_M_X64) && ! defined (__clang__) && ! defined (BLESSED_FORCE_SSE2)
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <immintrin.h>
 #if defined (PF_AVX2_INSTRUCTIONS_AVAILABLE)
  #define BLESSED_AVX2 1
namespace fjord
{
inline const bool hasAvx2 = IsProcessorFeaturePresent (PF_AVX2_INSTRUCTIONS_AVAILABLE) != 0;
}
 #endif
#endif

#ifndef BLESSED_AVX2
 #define BLESSED_AVX2 0
#endif
