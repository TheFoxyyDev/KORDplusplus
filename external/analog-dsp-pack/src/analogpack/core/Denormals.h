#pragma once

#include <atomic>
#include <cmath>
#include <cstdint>

#if defined(__SSE__) || defined(__x86_64__) || defined(_M_X64) || defined(_M_IX86)
#include <xmmintrin.h>
#define ANALOGPACK_DENORMALS_X86 1
#elif defined(__aarch64__)
#define ANALOGPACK_DENORMALS_ARM64 1
#endif

namespace analogpack {
inline std::atomic<bool>& denormalGuard() {
  static std::atomic<bool> on{true};
  return on;
}

class ScopedNoDenormals {
public:

  explicit ScopedNoDenormals(bool enable = true) noexcept : active_(enable) {
    if (!active_) return;
#if defined(ANALOGPACK_DENORMALS_X86)
    old_ = _mm_getcsr();
    _mm_setcsr(old_ | 0x8040u);
#elif defined(ANALOGPACK_DENORMALS_ARM64)
    std::uint64_t fpcr = 0;
    asm volatile("mrs %0, fpcr" : "=r"(fpcr));
    old_ = fpcr;
    asm volatile("msr fpcr, %0" : : "r"(fpcr | (std::uint64_t{1} << 24)));
#endif
  }

  ~ScopedNoDenormals() {
    if (!active_) return;
#if defined(ANALOGPACK_DENORMALS_X86)
    _mm_setcsr(old_);
#elif defined(ANALOGPACK_DENORMALS_ARM64)
    asm volatile("msr fpcr, %0" : : "r"(old_));
#endif
  }

  ScopedNoDenormals(const ScopedNoDenormals&) = delete;
  ScopedNoDenormals& operator=(const ScopedNoDenormals&) = delete;

private:
  bool active_ = true;
#if defined(ANALOGPACK_DENORMALS_X86)
  unsigned int old_ = 0;
#elif defined(ANALOGPACK_DENORMALS_ARM64)
  std::uint64_t old_ = 0;
#endif
};

inline float flushDenormal(float x) { return std::fabs(x) < 1e-15f ? 0.0f : x; }
inline double flushDenormal(double x) { return std::fabs(x) < 1e-30 ? 0.0 : x; }

}
