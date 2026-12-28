#pragma once

#include <algorithm>
#include <atomic>

#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
#define ANALOGPACK_SIMD_X86 1
#include <immintrin.h>
#if (defined(__GNUC__) || defined(__clang__)) && !defined(ANALOGPACK_PORTABLE_VECTORS)
#define ANALOGPACK_TARGET_AVX2 __attribute__((target("avx2")))
#define ANALOGPACK_SIMD_AVX2 1
#endif
#endif

namespace analogpack::simd {
enum class Level { Scalar = 0, Sse2 = 1, Avx2 = 2 };

inline Level detected() {
  static const Level l = [] {
#if defined(ANALOGPACK_SIMD_X86) && defined(__SSE2__)
#ifdef ANALOGPACK_SIMD_AVX2
    __builtin_cpu_init();
    if (__builtin_cpu_supports("avx2")) return Level::Avx2;
#endif
    return Level::Sse2;
#else
    return Level::Scalar;
#endif
  }();
  return l;
}

inline std::atomic<int>& limitStore() {
  static std::atomic<int> v{-1};
  return v;
}
inline void setLimit(Level l) { limitStore().store(static_cast<int>(l), std::memory_order_relaxed); }
inline void clearLimit() { limitStore().store(-1, std::memory_order_relaxed); }

inline Level level() {
  const int lim = limitStore().load(std::memory_order_relaxed);
  const Level d = detected();
  return lim < 0 ? d : static_cast<Level>(std::min(lim, static_cast<int>(d)));
}

}
