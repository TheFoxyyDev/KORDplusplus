#pragma once

#include "analogpack/eq/parts/NodalFilter.h"

namespace analogpack::channeleq {
inline constexpr double kThermalVolts = 0.02585;

using I2 = vec::Bits2;

inline D2 logD2(D2 x) {
  const I2 bits = vec::toBits(x);
  const I2 offset = I2{0x3FE6A09E667F3BCDull, 0x3FE6A09E667F3BCDull};
  const I2 shifted = bits - offset;
  const I2 bias = I2{1024, 1024};
  const I2 exponent = (shifted + (bias << 52)) >> 52;
  const I2 magic = I2{0x4330000000000000ull, 0x4330000000000000ull};
  const D2 e = vec::toDouble((exponent & I2{0xFFF, 0xFFF}) | magic) - both(4503599627370496.0 + 1024.0);
  const D2 m = vec::toDouble(bits - ((exponent - bias) << 52));
  const D2 z = (m - 1.0) / (m + 1.0), z2 = z * z;
  return e * 0.693147180559945309 +
         2.0 * z * (1.0 + z2 * (1.0 / 3.0 + z2 * (0.2 + z2 * (1.0 / 7.0 + z2 * (1.0 / 9.0 + z2 * (1.0 / 11.0))))));
}

inline bool bothBelow(D2 magnitude, double limit) { return magnitude[0] < limit && magnitude[1] < limit; }

inline D2 baseCurvature(D2 r) {
  if (bothBelow(vabs(r), 0.1)) {
    const D2 r2 = r * r;
    const D2 a = 0.5 - r * (1.0 / 3.0), b = 0.25 - r * 0.2, c = 1.0 / 6.0 - r * (1.0 / 7.0);
    return r2 * ((a + r2 * b) + (r2 * r2) * (c + r2 * 0.125));
  }
  const D2 inside = vmax(r, both(-0.9));
  return r - logD2(1.0 + inside) - (r - inside) * 10.0;
}

class SoftLimits {
public:
  SoftLimits(double low, double high, double knee)
      : low_(low), high_(high), knee_(knee), free_(std::min(-low, high) - knee) {}

  D2 excess(D2 v) const {
    if (bothBelow(vabs(v), free_)) return D2{};
    return over(-v, both(-low_)) - over(v, both(high_));
  }
  D2 operator()(D2 v) const { return v + excess(v); }
  D2 withTop(D2 v, D2 top) const { return v + over(-v, both(-low_)) - over(v, top); }

private:
  D2 over(D2 v, D2 limit) const {
    const D2 x = vmax(v - limit + knee_, D2{});
    return vec::select(x < both(2.0 * knee_), x * x * (0.25 / knee_), x - knee_);
  }
  double low_, high_, knee_, free_;
};

template <int K>
class ClassAStage {
public:
  StateSpace<K, 3, 3> net;
  double bias = 0.5e-3;
  SoftLimits limits{-8.0, 8.0, 0.25};

  void reset() { std::fill(std::begin(x_), std::end(x_), D2{}); }

  D2 tick(D2 in) {
    D2 v = net.d[0][0] * in, i = net.d[1][0] * in, out = net.d[2][0] * in;
    for (int k = 0; k < K; ++k) {
      v += net.c[0][k] * x_[k];
      i += net.c[1][k] * x_[k];
      out += net.c[2][k] * x_[k];
    }

    const double perBias = 1.0 / bias;
    D2 bend = baseCurvature(i * perBias) * bias;
    const D2 near = (i + (net.d[1][1] + 1.0) * bend) * perBias;
    bend = bothBelow(vabs(near), 0.3) ? baseCurvature(near) * bias : largeSwing(i * perBias) * bias;
    v += net.d[0][1] * bend;

    D2 excess = limits.excess(v);
    if (excess[0] != 0.0 || excess[1] != 0.0) excess /= net.d[0][2];
    out += net.d[2][1] * bend + net.d[2][2] * excess;

    advance(net, x_, {in, bend, excess});
    return out;
  }

private:

  D2 largeSwing(D2 linear) const {
    D2 bend{};
    for (int lane = 0; lane < 2; ++lane) {
      if (lane == 1 && linear[1] == linear[0]) return both(bend[0]);
      const double g = net.d[1][1][lane] + 1.0, target = std::min(linear[lane], 200.0);

      double u = target < -0.9 ? std::min((target + 1.0 - g) / g, 0.0) : std::log(1.0 + target);
      double e = std::exp(u);
      for (int step = 0; step < 8; ++step) {
        const double move = ((1.0 - g) * (e - 1.0) + g * u - target) / ((1.0 - g) * e + g);
        u -= move;
        if (std::fabs(move) < 1e-3) {
          e *= 1.0 - move;
          break;
        }
        e = std::exp(u);
      }
      bend[lane] = e - 1.0 - u;
    }
    return bend;
  }
  D2 x_[K] = {};
};

template <int K, bool Loaded = false, bool Draws = false>
class ClipStage {
public:
  static constexpr int kInputs = Loaded ? 3 : 2, kOutputs = Draws ? 3 : 2;
  StateSpace<K, kInputs, kOutputs> net;
  SoftLimits limits{-8.0, 8.0, 0.25};

  void reset() {
    std::fill(std::begin(x_), std::end(x_), D2{});
    drawn_ = D2{};
  }
  D2 drawn() const { return drawn_; }

  D2 tick(D2 in, D2 load = D2{}) {
    std::array<D2, static_cast<std::size_t>(kInputs)> u{in};
    if constexpr (Loaded) u[2] = load;
    D2 v = net.d[0][0] * in, out = net.d[1][0] * in;
    if constexpr (Loaded) v += net.d[0][2] * load, out += net.d[1][2] * load;
    for (int k = 0; k < K; ++k) {
      v += net.c[0][k] * x_[k];
      out += net.c[1][k] * x_[k];
    }
    u[1] = limits.excess(v) / net.d[0][1];
    out += net.d[1][1] * u[1];
    if constexpr (Draws) {
      drawn_ = net.d[2][0] * in + net.d[2][1] * u[1];
      for (int k = 0; k < K; ++k) drawn_ += net.c[2][k] * x_[k];
    }
    advance(net, x_, u);
    return out;
  }

private:
  D2 x_[K] = {}, drawn_{};
};

}
