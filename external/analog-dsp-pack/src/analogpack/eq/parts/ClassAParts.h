#pragma once

#include "analogpack/eq/parts/NodalFilter.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <string>
#include <vector>

namespace analogpack::channeleq {
inline constexpr double kClassAPi = 3.14159265358979323846;
inline constexpr double kClassAVolts = 8.6856;

inline int stepOf(float position, int steps) {
  return static_cast<int>(std::lround(std::clamp(position, 0.0f, 1.0f) * static_cast<float>(steps - 1)));
}
constexpr float stepPosition(int step, int steps) { return static_cast<float>(step) / static_cast<float>(steps - 1); }
template <std::size_t N>
double stepped(const std::array<double, N>& values, double position) {
  return values[static_cast<std::size_t>(stepOf(static_cast<float>(position), static_cast<int>(N)))];
}

inline std::string stepHzText(double hz) {
  if (hz <= 0.0 || hz >= 40000.0) return "off";
  char b[24];
  if (hz >= 1000.0) std::snprintf(b, sizeof b, "%.1f kHz", hz / 1000.0);
  else std::snprintf(b, sizeof b, "%.0f Hz", hz);
  return b;
}
inline std::string stepDbText(int db) {
  char b[16];
  std::snprintf(b, sizeof b, db == 0 ? "%d dB" : "%+d dB", db);
  return b;
}

inline int innerFactor(int oversampling) { return std::clamp(2 * oversampling, 4, 8); }

struct Glide {
  double now = 0.0;
  bool to(double target, double amount, bool jump) {
    if (now == target) return false;
    now = jump || std::fabs(target - now) < 1e-4 ? target : now + amount * (target - now);
    return true;
  }
};

struct TopEnd {
  double b0 = 1.0, a1 = 0.0, a2 = 0.0;
  TopEnd(double rate, double corner) {
    const double g = 20e3 / corner / std::tan(kClassAPi * std::min(20e3 / rate, 0.45));
    const double k = 1.0 / g, a0 = 1.0 + std::sqrt(2.0) / k + 1.0 / (k * k);
    b0 = 1.0 / a0;
    a1 = 2.0 * (1.0 - 1.0 / (k * k)) / a0;
    a2 = (1.0 - std::sqrt(2.0) / k + 1.0 / (k * k)) / a0;
  }

  double power(double phase) const {
    const double c = std::cos(phase), c2 = std::cos(2.0 * phase), s = std::sin(phase), s2 = std::sin(2.0 * phase);
    const double re = 1.0 + a1 * c + a2 * c2, im = a1 * s + a2 * s2, n = 2.0 + 2.0 * c;
    return b0 * b0 * n * n / (re * re + im * im);
  }
};

struct CurveGrid {
  double sampleRate = 0.0;
  int factor = 0;
  std::vector<double> hz;
  std::vector<D2> re, im;

  bool same(double rate, int oversampling) const { return rate == sampleRate && oversampling == factor; }

  template <typename Visit>
  bool set(double rate, int oversampling, const double* wanted, int count, Visit visit) {
    const auto n = static_cast<std::size_t>(count);
    if (same(rate, oversampling) && n == hz.size() && std::equal(hz.begin(), hz.end(), wanted)) return false;
    sampleRate = rate;
    factor = oversampling;
    hz.assign(wanted, wanted + count);
    re.assign((n + 1) / 2, D2{});
    im.assign((n + 1) / 2, D2{});
    for (std::size_t i = 0; i < re.size() * 2; ++i) {
      const double f = std::clamp(wanted[std::min(i, n - 1)], 1.0, 0.49 * rate);
      const double phase = 2.0 * kClassAPi * f / (rate * oversampling), half = std::sin(0.5 * phase);
      re[i / 2][i % 2] = -2.0 * half * half;
      im[i / 2][i % 2] = std::sin(phase);
      if (i < n) visit(i, f, phase);
    }
    return true;
  }
};

class GainScale {
public:
  template <typename Measure>
  explicit GainScale(Measure measure) {
    const double zero = measure(0.5f);
    for (int i = 0; i <= kPoints; ++i) db_[static_cast<std::size_t>(i)] = measure(static_cast<float>(i) / kPoints) - zero;
  }
  double at(double position) const {
    const double x = std::clamp(position, 0.0, 1.0) * kPoints;
    const int i = std::min(static_cast<int>(x), kPoints - 1);
    const double a = db_[static_cast<std::size_t>(i)], b = db_[static_cast<std::size_t>(i + 1)];
    return a + (x - i) * (b - a);
  }

private:
  static constexpr int kPoints = 64;
  std::array<double, kPoints + 1> db_{};
};

}
