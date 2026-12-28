#pragma once

#include <algorithm>
#include <cmath>
#include <numbers>

namespace analogpack::tubeeq {
class TubeStage {
public:

  static constexpr double kDrive = 0.55, kBias = 0.3, kImbalance = 0.06;

  static constexpr double kFluxRefHz = 20.0, kCornerHz = 3.0, kSaturation = 0.8;
  static constexpr double kLeakageHz = 40000.0;

  void prepare(double sampleRate) {
    fluxStep_ = 2.0 * std::numbers::pi * kFluxRefHz / sampleRate;
    fluxLeak_ = 1.0 - 2.0 * std::numbers::pi * 0.5 / sampleRate;
    lowpass_ = 1.0 - std::exp(-2.0 * std::numbers::pi * std::min(kLeakageHz, 0.45 * sampleRate) / sampleRate);
    reset();
  }
  void reset() { flux_ = lp_ = 0.0; }

  static double fastTanh(double x) {
    if (x > 4.97) return 1.0;
    if (x < -4.97) return -1.0;
    const double x2 = x * x;
    return x * (135135.0 + x2 * (17325.0 + x2 * (378.0 + x2))) / (135135.0 + x2 * (62370.0 + x2 * (3150.0 + 28.0 * x2)));
  }

  static double half(double x) {
    static const double t = std::tanh(kBias), slope = kDrive * (1.0 - t * t);
    return (fastTanh(kDrive * x + kBias) - t) / slope;
  }

  static double pushPull(double x) {
    return 0.5 * ((1.0 + kImbalance) * half(x) - (1.0 - kImbalance) * half(-x));
  }

  double process(double x) {
    const double v = pushPull(x);

    const double f = flux_;
    const double magnetizing = (kCornerHz / kFluxRefHz) * f + kSaturation * f * f * f / (1.0 + 0.25 * f * f);
    const double out = v - magnetizing;
    flux_ = flux_ * fluxLeak_ + fluxStep_ * out;
    lp_ += lowpass_ * (out - lp_);
    return lp_;
  }

private:
  double fluxStep_ = 0.0, fluxLeak_ = 1.0, lowpass_ = 1.0;
  double flux_ = 0.0, lp_ = 0.0;
};

}
