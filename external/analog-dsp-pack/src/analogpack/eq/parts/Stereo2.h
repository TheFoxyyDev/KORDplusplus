#pragma once

#include "analogpack/core/Vec.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace analogpack::channeleq {
using D2 = vec::Double2;

inline D2 both(double v) { return D2{v, v}; }
inline D2 vmin(D2 a, D2 b) { return vec::select(a < b, a, b); }
inline D2 vmax(D2 a, D2 b) { return vec::select(a > b, a, b); }
inline D2 vabs(D2 a) { return vmax(a, -a); }

template <int Half>
class HalfbandStage {
public:
  static constexpr int kDelay = 2 * Half - 1;

  void prepare(double attenuation) {
    const auto bessel = [](double x) {
      double sum = 1.0, term = 1.0;
      for (int k = 1; k < 40; ++k) sum += term *= (x / (2.0 * k)) * (x / (2.0 * k));
      return sum;
    };
    const double over = attenuation - 21.0;
    const double beta = attenuation > 50.0 ? 0.1102 * (attenuation - 8.7) : 0.5842 * std::pow(over, 0.4) + 0.07886 * over;
    double sum = 0.0;
    for (int k = 0; k < Half; ++k) {
      const double m = 2.0 * k + 1.0, x = m / (2.0 * Half);
      const double v = std::sin(m * 1.5707963267948966) / (m * 3.141592653589793) *
                       bessel(beta * std::sqrt(std::max(0.0, 1.0 - x * x))) / bessel(beta);
      h_[static_cast<std::size_t>(k)] = both(v);
      sum += 2.0 * v;
    }
    for (D2& v : h_) v *= both(0.5 / sum);
    reset();
  }
  void reset() {
    up_.fill(D2{});
    downEven_.fill(D2{});
    downOdd_.fill(D2{});
    upPos_ = downPos_ = 0;
  }

  void up(D2 in, D2* out) {
    const D2* x = push(up_, upPos_, in);
    out[0] = fir(x) * both(2.0);
    out[1] = x[Half - 1];
  }

  D2 down(const D2* in) {
    int pos = downPos_;
    const D2* odd = push(downOdd_, pos, in[1]);
    const D2* even = push(downEven_, downPos_, in[0]);
    return fir(even) + both(0.5) * odd[Half];
  }

private:
  static constexpr int kHistory = 2 * Half;
  using Ring = std::array<D2, static_cast<std::size_t>(2 * kHistory)>;
  static const D2* push(Ring& ring, int& pos, D2 v) {
    pos = pos == 0 ? kHistory - 1 : pos - 1;
    ring[static_cast<std::size_t>(pos)] = v;
    ring[static_cast<std::size_t>(pos + kHistory)] = v;
    return ring.data() + pos;
  }
  D2 fir(const D2* x) const {
    D2 s{};
    for (int k = 0; k < Half; ++k) s += h_[static_cast<std::size_t>(k)] * (x[Half - 1 - k] + x[Half + k]);
    return s;
  }
  std::array<D2, static_cast<std::size_t>(Half)> h_{};
  Ring up_{}, downEven_{}, downOdd_{};
  int upPos_ = 0, downPos_ = 0;
};

class StereoOversampler {
public:

  void prepare(int factor, double sampleRate) {
    factor_ = factor <= 1 ? 1 : factor <= 2 ? 2 : factor <= 4 ? 4 : 8;

    const double width = std::clamp((sampleRate - 40000.0) / (2.0 * sampleRate), 0.0, 0.25);
    first_.prepare(std::clamp(8.0 + 62.0 * 2.285 * 6.283185307179586 * width, 60.0, 100.0));
    second_.prepare(62.0);
    third_.prepare(50.0);
    reset();
  }
  void reset() {
    first_.reset();
    second_.reset();
    third_.reset();
    hold2_ = hold4_ = D2{};
  }
  int factor() const { return factor_; }

  int latencyFrames() const { return factor_ == 1 ? 0 : factor_ == 2 ? 31 : factor_ == 4 ? 35 : 36; }

  template <typename F>
  D2 tick(D2 in, F&& f) {
    if (factor_ == 1) return f(in);
    D2 a[2];
    first_.up(in, a);
    for (D2& x : a) x = factor_ == 2 ? f(x) : level2(x, f);
    return first_.down(a);
  }

private:
  template <typename F>
  D2 level2(D2 in, F& f) {
    D2 a[2];
    second_.up(in, a);
    for (D2& x : a) x = factor_ == 4 ? f(x) : level4(x, f);
    return std::exchange(hold2_, second_.down(a));
  }
  template <typename F>
  D2 level4(D2 in, F& f) {
    D2 a[2];
    third_.up(in, a);
    for (D2& x : a) x = f(x);
    return std::exchange(hold4_, third_.down(a));
  }
  int factor_ = 4;
  HalfbandStage<16> first_;
  HalfbandStage<4> second_;
  HalfbandStage<2> third_;
  D2 hold2_{}, hold4_{};
};

}
