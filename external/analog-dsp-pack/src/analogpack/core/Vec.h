#pragma once
// Two doubles processed side by side (left/right channel, or two unknowns of one circuit).
//
// GCC and Clang use their built-in vector types. Compilers without them (MSVC) get the small structs below, which do
// the same arithmetic in the same order, so results match. Define ANALOGPACK_PORTABLE_VECTORS to force the structs.

#include <cstdint>
#include <cstring>

#if !defined(ANALOGPACK_PORTABLE_VECTORS) && !defined(__GNUC__) && !defined(__clang__)
#define ANALOGPACK_PORTABLE_VECTORS 1
#endif

#if defined(_MSC_VER) && !defined(__clang__)
#define ANALOGPACK_INLINE __forceinline
#define ANALOGPACK_INLINE_LAMBDA
#else
#define ANALOGPACK_INLINE __attribute__((always_inline)) inline
#define ANALOGPACK_INLINE_LAMBDA __attribute__((always_inline))
#endif

namespace analogpack::vec {

#ifndef ANALOGPACK_PORTABLE_VECTORS

// For code that is generic over the vector width
#define ANALOGPACK_PICK(mask, yes, no) ((mask) ? (yes) : (no))

typedef double Double2 __attribute__((vector_size(16)));
typedef double Double2a __attribute__((vector_size(16), may_alias));               // reads plain double arrays, aligned
typedef double Double2u __attribute__((vector_size(16), aligned(8), may_alias));   // ... unaligned
typedef long long Mask2 __attribute__((vector_size(16)));
typedef unsigned long long Bits2 __attribute__((vector_size(16)));

template <class Mask>
inline Double2 select(Mask mask, Double2 yes, Double2 no) { return mask ? yes : no; }
inline Bits2 toBits(Double2 v) { return reinterpret_cast<Bits2>(v); }
inline Double2 toDouble(Bits2 v) { return reinterpret_cast<Double2>(v); }

#else

#define ANALOGPACK_PICK(mask, yes, no) (::analogpack::vec::select((mask), (yes), (no)))

struct Mask2 {
  bool v[2];
};

struct Double2 {
  double v[2];
  double& operator[](int i) { return v[i]; }
  double operator[](int i) const { return v[i]; }
  Double2 operator-() const { return {{-v[0], -v[1]}}; }
  Double2& operator+=(Double2 b) { v[0] += b.v[0], v[1] += b.v[1]; return *this; }
  Double2& operator-=(Double2 b) { v[0] -= b.v[0], v[1] -= b.v[1]; return *this; }
  Double2& operator*=(Double2 b) { v[0] *= b.v[0], v[1] *= b.v[1]; return *this; }
  Double2& operator*=(double b) { v[0] *= b, v[1] *= b; return *this; }
  Double2& operator/=(Double2 b) { v[0] /= b.v[0], v[1] /= b.v[1]; return *this; }
  Double2& operator/=(double b) { v[0] /= b, v[1] /= b; return *this; }
  friend Double2 operator+(Double2 a, Double2 b) { return {{a.v[0] + b.v[0], a.v[1] + b.v[1]}}; }
  friend Double2 operator-(Double2 a, Double2 b) { return {{a.v[0] - b.v[0], a.v[1] - b.v[1]}}; }
  friend Double2 operator*(Double2 a, Double2 b) { return {{a.v[0] * b.v[0], a.v[1] * b.v[1]}}; }
  friend Double2 operator/(Double2 a, Double2 b) { return {{a.v[0] / b.v[0], a.v[1] / b.v[1]}}; }
  friend Double2 operator+(Double2 a, double b) { return {{a.v[0] + b, a.v[1] + b}}; }
  friend Double2 operator+(double a, Double2 b) { return {{a + b.v[0], a + b.v[1]}}; }
  friend Double2 operator-(Double2 a, double b) { return {{a.v[0] - b, a.v[1] - b}}; }
  friend Double2 operator-(double a, Double2 b) { return {{a - b.v[0], a - b.v[1]}}; }
  friend Double2 operator*(Double2 a, double b) { return {{a.v[0] * b, a.v[1] * b}}; }
  friend Double2 operator*(double a, Double2 b) { return {{a * b.v[0], a * b.v[1]}}; }
  friend Double2 operator/(Double2 a, double b) { return {{a.v[0] / b, a.v[1] / b}}; }
  friend Double2 operator/(double a, Double2 b) { return {{a / b.v[0], a / b.v[1]}}; }
  friend Mask2 operator<(Double2 a, Double2 b) { return {{a.v[0] < b.v[0], a.v[1] < b.v[1]}}; }
  friend Mask2 operator>(Double2 a, Double2 b) { return {{a.v[0] > b.v[0], a.v[1] > b.v[1]}}; }
};
using Double2a = Double2;
using Double2u = Double2;

struct Bits2 {
  std::uint64_t v[2];
  friend Bits2 operator+(Bits2 a, Bits2 b) { return {{a.v[0] + b.v[0], a.v[1] + b.v[1]}}; }
  friend Bits2 operator-(Bits2 a, Bits2 b) { return {{a.v[0] - b.v[0], a.v[1] - b.v[1]}}; }
  friend Bits2 operator&(Bits2 a, Bits2 b) { return {{a.v[0] & b.v[0], a.v[1] & b.v[1]}}; }
  friend Bits2 operator|(Bits2 a, Bits2 b) { return {{a.v[0] | b.v[0], a.v[1] | b.v[1]}}; }
  friend Bits2 operator<<(Bits2 a, int n) { return {{a.v[0] << n, a.v[1] << n}}; }
  friend Bits2 operator>>(Bits2 a, int n) { return {{a.v[0] >> n, a.v[1] >> n}}; }
};

inline Double2 select(Mask2 mask, Double2 yes, Double2 no) {
  return {{mask.v[0] ? yes.v[0] : no.v[0], mask.v[1] ? yes.v[1] : no.v[1]}};
}
inline Bits2 toBits(Double2 v) {
  Bits2 b;
  std::memcpy(&b, &v, sizeof b);
  return b;
}
inline Double2 toDouble(Bits2 v) {
  Double2 d;
  std::memcpy(&d, &v, sizeof d);
  return d;
}

#endif

}  // namespace analogpack::vec
