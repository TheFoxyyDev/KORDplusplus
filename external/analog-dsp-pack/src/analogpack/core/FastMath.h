#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace analogpack::fmath {
namespace detail {
inline std::uint64_t bits(double x) {
  std::uint64_t u;
  std::memcpy(&u, &x, sizeof u);
  return u;
}
inline double fromBits(std::uint64_t u) {
  double x;
  std::memcpy(&x, &u, sizeof x);
  return x;
}

inline constexpr double kRoundMagic = 6755399441055744.0;

inline constexpr double kExp2Table[32] = {
    0x1.0000000000000p+0, 0x1.059b0d3158574p+0, 0x1.0b5586cf9890fp+0, 0x1.11301d0125b51p+0, 0x1.172b83c7d517bp+0,
    0x1.1d4873168b9aap+0, 0x1.2387a6e756238p+0, 0x1.29e9df51fdee1p+0, 0x1.306fe0a31b715p+0, 0x1.371a7373aa9cbp+0,
    0x1.3dea64c123422p+0, 0x1.44e086061892dp+0, 0x1.4bfdad5362a27p+0, 0x1.5342b569d4f82p+0, 0x1.5ab07dd485429p+0,
    0x1.6247eb03a5585p+0, 0x1.6a09e667f3bcdp+0, 0x1.71f75e8ec5f74p+0, 0x1.7a11473eb0187p+0, 0x1.82589994cce13p+0,
    0x1.8ace5422aa0dbp+0, 0x1.93737b0cdc5e5p+0, 0x1.9c49182a3f090p+0, 0x1.a5503b23e255dp+0, 0x1.ae89f995ad3adp+0,
    0x1.b7f76f2fb5e47p+0, 0x1.c199bdd85529cp+0, 0x1.cb720dcef9069p+0, 0x1.d5818dcfba487p+0, 0x1.dfc97337b9b5fp+0,
    0x1.ea4afa2a490dap+0, 0x1.f50765b6e4540p+0};
inline constexpr double kInvLn2x32 = 46.16624130844683;
inline constexpr double kLn2x32Hi = 0x1.62e42fee00000p-6;
inline constexpr double kLn2x32Lo = 0x1.a39ef35793c76p-38;
inline constexpr double kLn2Hi = 0x1.62e42fee00000p-1;
inline constexpr double kLn2Lo = 0x1.a39ef35793c76p-33;

inline double atanhTail(double z) {
  const double z2 = z * z, z4 = z2 * z2, z8 = z4 * z4;
  const double a = 2.0 / 3.0 + z * (2.0 / 5.0), b = 2.0 / 7.0 + z * (2.0 / 9.0), c = 2.0 / 11.0 + z * (2.0 / 13.0);
  const double d = 2.0 / 15.0 + z * (2.0 / 17.0), e = 2.0 / 19.0 + z * (2.0 / 21.0);
  return z * ((a + z2 * b) + z4 * (c + z2 * d) + z8 * e);
}

struct LogEntry {
  double invc, log2c;
};
inline constexpr LogEntry kLog2Table[32] = {
    {0x1.0000000000000p+0, 0x0.0p+0}, {0x1.e9131abf0b767p-1, 0x1.0eb389fa29f9dp-4},
    {0x1.dae6076b981dbp-1, 0x1.bc84240adabb9p-4}, {0x1.cd85689039b0bp-1, 0x1.32ae9e278ae19p-3},
    {0x1.c0e070381c0e0p-1, 0x1.84c2bd02f03b6p-3}, {0x1.b4e81b4e81b4fp-1, 0x1.d49ee4c32596cp-3},
    {0x1.a98ef606a63bep-1, 0x1.11307dad30b74p-2}, {0x1.9ec8e951033d9p-1, 0x1.37124cea4cdedp-2},
    {0x1.948b0fcd6e9e0p-1, 0x1.5c01a39fbd689p-2}, {0x1.8acb90f6bf3aap-1, 0x1.800a563161c53p-2},
    {0x1.8181818181818p-1, 0x1.a33760a7f6051p-2}, {0x1.78a4c8178a4c8p-1, 0x1.c592fad295b57p-2},
    {0x1.702e05c0b8170p-1, 0x1.e726aa1e754d3p-2}, {0x1.6816816816817p-1, 0x1.03fda8b97997ep-1},
    {0x1.6058160581606p-1, 0x1.140c9faa1e543p-1}, {0x1.58ed2308158edp-1, 0x1.23c41d42727c8p-1},
    {0x1.51d07eae2f815p-1, 0x1.3327c6ab49ca7p-1}, {0x1.4afd6a052bf5bp-1, 0x1.423b07e986aa8p-1},
    {0x1.446f86562d9fbp-1, 0x1.510118708a8f9p-1}, {0x1.3e22cbce4a902p-1, 0x1.5f7cff41e09b0p-1},
    {0x1.3813813813814p-1, 0x1.6db196a761949p-1}, {0x1.323e34a2b10bfp-1, 0x1.7ba18f93502e5p-1},
    {0x1.2c9fb4d812ca0p-1, 0x1.894f74b06ef8bp-1}, {0x1.27350b8812735p-1, 0x1.96bdad2acb5f6p-1},
    {0x1.21fb78121fb78p-1, 0x1.a3ee7f38e181fp-1}, {0x1.1cf06ada2811dp-1, 0x1.b0e4126bcc86cp-1},
    {0x1.1811811811812p-1, 0x1.bda071cc67e6cp-1}, {0x1.135c81135c811p-1, 0x1.ca258dca93317p-1},
    {0x1.0ecf56be69c90p-1, 0x1.d6753e032ea0fp-1}, {0x1.0a6810a6810a7p-1, 0x1.e29142e0e013fp-1},
    {0x1.0624dd2f1a9fcp-1, 0x1.ee7b471b3a950p-1}, {0x1.0204081020408p-1, 0x1.fa34e1177c234p-1}};

inline double log2Float(float x) {
  std::uint32_t u;
  std::memcpy(&u, &x, sizeof u);
  const int k = static_cast<int>(u >> 23) - 127;
  const std::uint32_t mant = u & 0x7FFFFFu;
  const LogEntry& e = kLog2Table[mant >> 18];
  const double m = 1.0 + static_cast<double>(mant) * 0x1p-23;
  const double r = m * e.invc - 1.0;
  const double r2 = r * r;

  const double p = r - r2 * (0.5 - r * (1.0 / 3.0)) + r2 * r2 * (-0.25 + r * 0.2 - r2 * (1.0 / 6.0));
  return static_cast<double>(k) + e.log2c + p * 1.4426950408889634;
}

inline double exp2Double(double t) {
  const double kd = t * 32.0 + kRoundMagic;
  const auto k = static_cast<std::int64_t>(static_cast<std::int32_t>(static_cast<std::uint32_t>(bits(kd))));
  const double f = (t - (kd - kRoundMagic) * (1.0 / 32.0)) * 0.6931471805599453;
  const double f2 = f * f;
  const double q = f + f2 * (0.5 + f * (1.0 / 6.0) + f2 * (1.0 / 24.0));
  const double tj = kExp2Table[k & 31];
  return (tj + tj * q) * fromBits(static_cast<std::uint64_t>((k >> 5) + 1023) << 52);
}

}

namespace own {
inline float exp2f(float x) {
  if (!(std::fabs(x) < 125.0f)) return std::exp2(x);
  return static_cast<float>(detail::exp2Double(x));
}
inline float expf(float x) {
  const double t = static_cast<double>(x) * 1.4426950408889634;
  if (!(std::fabs(t) < 125.0)) return std::exp(x);
  return static_cast<float>(detail::exp2Double(t));
}
inline float log2f(float x) {
  if (!(x >= 0x1p-126f && x <= 0x1.fffffep127f)) return std::log2(x);
  return static_cast<float>(detail::log2Float(x));
}
inline float logf(float x) {
  if (!(x >= 0x1p-126f && x <= 0x1.fffffep127f)) return std::log(x);
  return static_cast<float>(detail::log2Float(x) * 0.6931471805599453);
}
inline float log10f(float x) {
  if (!(x >= 0x1p-126f && x <= 0x1.fffffep127f)) return std::log10(x);
  return static_cast<float>(detail::log2Float(x) * 0.30102999566398120);
}

inline float powf(float x, float y) {
  if (x == 0.0f && y > 0.0f) return 0.0f;
  if (!(x >= 0x1p-126f && x <= 0x1.fffffep127f) || !std::isfinite(y)) return std::pow(x, y);
  const double t = static_cast<double>(y) * detail::log2Float(x);
  if (!(std::fabs(t) < 125.0)) return std::pow(x, y);
  return static_cast<float>(detail::exp2Double(t));
}

}

#if defined(_WIN32) || defined(ANALOGPACK_FMATH_OWN)
inline float exp2f(float x) { return own::exp2f(x); }
inline float expf(float x) { return own::expf(x); }
inline float log2f(float x) { return own::log2f(x); }
inline float logf(float x) { return own::logf(x); }
inline float log10f(float x) { return own::log10f(x); }
inline float powf(float x, float y) { return own::powf(x, y); }
#else
inline float exp2f(float x) { return std::exp2(x); }
inline float expf(float x) { return std::exp(x); }
inline float log2f(float x) { return std::log2(x); }
inline float logf(float x) { return std::log(x); }
inline float log10f(float x) { return std::log10(x); }
inline float powf(float x, float y) { return std::pow(x, y); }
#endif

inline float dbToGainf(float db) { return powf(10.0f, db / 20.0f); }

inline double exp(double x) {
  if (!(x > -700.0 && x < 709.0)) return std::exp(x);
  const double kd = x * detail::kInvLn2x32 + detail::kRoundMagic;

  const auto k = static_cast<std::int64_t>(static_cast<std::int32_t>(static_cast<std::uint32_t>(detail::bits(kd))));
  const double kf = kd - detail::kRoundMagic;
  const double r = (x - kf * detail::kLn2x32Hi) - kf * detail::kLn2x32Lo;

  const double r2 = r * r;
  const double a = 0.5 + r * (1.0 / 6.0), b = 1.0 / 24.0 + r * (1.0 / 120.0);
  const double q = r + r2 * (a + r2 * (b + r2 * (1.0 / 720.0)));
  const double t = detail::kExp2Table[k & 31];
  const std::int64_t m = k >> 5;
  const double scale = detail::fromBits(static_cast<std::uint64_t>(m + 1023) << 52);
  return (t + t * q) * scale;
}

namespace own {
inline double log(double x) {
  if (!(x >= 0x1p-1021 && x < 0x1p1023)) return std::log(x);
  const std::uint64_t u = detail::bits(x);
  std::int64_t k = static_cast<std::int64_t>(u >> 52) - 1023;
  double m = detail::fromBits((u & 0x000FFFFFFFFFFFFFull) | 0x3FF0000000000000ull);
  if (m > 1.4142135623730951) {
    m *= 0.5;
    ++k;
  }
  const double f = m - 1.0;
  const double s = f / (2.0 + f);
  const double kf = static_cast<double>(k);
  return kf * detail::kLn2Hi + (2.0 * s + (s * detail::atanhTail(s * s) + kf * detail::kLn2Lo));
}

inline double pow(double x, double y) {
  if (x == 0.0 && y > 0.0) return 0.0;
  if (!(x > 0.0 && x < 0x1p1023) || !std::isfinite(y)) return std::pow(x, y);
  return exp(y * log(x));
}
inline double exp2(double x) { return exp(x * 0.6931471805599453); }
inline double log2(double x) { return log(x) * 1.4426950408889634; }
inline double log10(double x) { return log(x) * 0.4342944819032518; }

}

inline double log1p(double x) {
  if (x > -0.2928932188134524 && x < 0.41421356237309503) {
    const double s = x / (2.0 + x);
    return 2.0 * s + s * detail::atanhTail(s * s);
  }
  if (x >= 0.41421356237309503 && x < 1.8284271247461903) {
    const double s = (x - 1.0) / (x + 3.0);
    return detail::kLn2Hi + (2.0 * s + (s * detail::atanhTail(s * s) + detail::kLn2Lo));
  }
  if (x > -1.0 && x < 0x1p1022) return own::log(1.0 + x);
  return std::log1p(x);
}

#if defined(_WIN32) || defined(ANALOGPACK_FMATH_OWN)
inline double log(double x) { return own::log(x); }
inline double pow(double x, double y) { return own::pow(x, y); }
inline double exp2(double x) { return own::exp2(x); }
inline double log2(double x) { return own::log2(x); }
inline double log10(double x) { return own::log10(x); }
#else
inline double log(double x) { return std::log(x); }
inline double pow(double x, double y) { return std::pow(x, y); }
inline double exp2(double x) { return std::exp2(x); }
inline double log2(double x) { return std::log2(x); }
inline double log10(double x) { return std::log10(x); }
#endif

inline double dbToGain(double db) { return pow(10.0, db / 20.0); }

inline void softplusLogistic(double x, double& softplus, double& logistic) {
  const double e = exp(-std::fabs(x));

  const bool small = e < 0.41421356237309503;
  const double num = small ? e : e - 1.0, den = small ? 2.0 + e : e + 3.0;
  const double r = 1.0 / ((1.0 + e) * den);
  const double s = num * (1.0 + e) * r;
  const double ln2Hi = small ? 0.0 : detail::kLn2Hi, ln2Lo = small ? 0.0 : detail::kLn2Lo;
  softplus = std::max(x, 0.0) + (ln2Hi + (2.0 * s + (s * detail::atanhTail(s * s) + ln2Lo)));
  logistic = (x >= 0.0 ? 1.0 : e) * den * r;
}

inline void sincos(double x, double& s, double& c) {
  if (!(std::fabs(x) < 1e5)) {
    s = std::sin(x);
    c = std::cos(x);
    return;
  }
  constexpr double kTwoOverPi = 0.6366197723675814;
  constexpr double kPio2A = 1.5707963267341256, kPio2B = 6.077100506303966e-11, kPio2C = 2.0222662487959506e-21;
  const double kd = x * kTwoOverPi + detail::kRoundMagic;
  const auto q = static_cast<unsigned>(detail::bits(kd) & 3u);
  const double kf = kd - detail::kRoundMagic;
  const double r = ((x - kf * kPio2A) - kf * kPio2B) - kf * kPio2C;
  const double z = r * r;

  double ps = -1.0 / 355687428096000.0;
  ps = ps * z + 1.0 / 1307674368000.0;
  ps = ps * z - 1.0 / 6227020800.0;
  ps = ps * z + 1.0 / 39916800.0;
  ps = ps * z - 1.0 / 362880.0;
  ps = ps * z + 1.0 / 5040.0;
  ps = ps * z - 1.0 / 120.0;
  ps = ps * z + 1.0 / 6.0;
  const double sr = r - r * z * ps;
  double pc = 1.0 / 6402373705728000.0;
  pc = pc * z - 1.0 / 20922789888000.0;
  pc = pc * z + 1.0 / 87178291200.0;
  pc = pc * z - 1.0 / 479001600.0;
  pc = pc * z + 1.0 / 3628800.0;
  pc = pc * z - 1.0 / 40320.0;
  pc = pc * z + 1.0 / 720.0;
  pc = pc * z - 1.0 / 24.0;
  const double cr = 1.0 - 0.5 * z + z * z * (-pc);
  switch (q) {
    case 0: s = sr; c = cr; break;
    case 1: s = cr; c = -sr; break;
    case 2: s = -sr; c = -cr; break;
    default: s = -cr; c = sr; break;
  }
}

#if defined(_WIN32) || defined(ANALOGPACK_FMATH_OWN)
inline double sin(double x) {
  double s, c;
  sincos(x, s, c);
  return s;
}
inline double cos(double x) {
  double s, c;
  sincos(x, s, c);
  return c;
}
inline double tan(double x) {
  double s, c;
  sincos(x, s, c);
  return s / c;
}
#else
inline double sin(double x) { return std::sin(x); }
inline double cos(double x) { return std::cos(x); }
inline double tan(double x) { return std::tan(x); }
#endif

#if defined(_WIN32) || defined(ANALOGPACK_FMATH_OWN)
inline float sinf(float x) { return static_cast<float>(sin(x)); }
inline float cosf(float x) { return static_cast<float>(cos(x)); }
inline float log1pf(float x) { return static_cast<float>(log1p(x)); }
#else
inline float sinf(float x) { return std::sin(x); }
inline float cosf(float x) { return std::cos(x); }
inline float log1pf(float x) { return std::log1p(x); }
#endif

}
