#pragma once

#include <array>
#include <cmath>

namespace analogpack::lacomp {
class OptoCell {
public:

  struct Trap {
    double capacity, release, capture;
  };

  static constexpr double kTauFast = 0.045;
  static constexpr double kMaxConductance = 320.0;
  static constexpr int kTraps = 2;
  static constexpr Trap kTrapTable[kTraps] = {
      {50.0, 0.9, 12.5},
      {150.0, 2.8, 1.9},
  };

  static constexpr double kColdEfficiency = 0.15, kSensitizeRate = 1.0, kSensitizeHold = 60.0;

  void prepare(double sampleRate) {
    dt_ = 1.0 / (sampleRate > 0.0 ? sampleRate : 48000.0);
    reset();
  }
  void reset() {
    x_ = sensitized_ = 0.0;
    fill_ = {};
  }

  static double light(double v) {
    const double a = v < 0.0 ? -v : v;
    return a * a * a;
  }

  double step(double lightLevel) {
    const double sens = dt_ * kSensitizeRate * std::sqrt(lightLevel);
    sensitized_ = (sensitized_ + sens) / (1.0 + sens + dt_ / kSensitizeHold);

    const double gen = lightLevel / kTauFast * (kColdEfficiency + (1.0 - kColdEfficiency) * sensitized_);

    double feed = gen, loss = gen / kMaxConductance + 1.0 / kTauFast;
    for (int i = 0; i < kTraps; ++i) {
      const Trap& t = kTrapTable[i];
      const double f = fill_[static_cast<std::size_t>(i)];
      feed += t.capacity * f / t.release;
      loss += t.capture * (1.0 - f);
    }
    x_ = (x_ + dt_ * feed) / (1.0 + dt_ * loss);

    for (int i = 0; i < kTraps; ++i) {
      const Trap& t = kTrapTable[i];
      double& f = fill_[static_cast<std::size_t>(i)];
      const double c = dt_ * t.capture * x_ / t.capacity;
      f = (f + c) / (1.0 + c + dt_ / t.release);
    }
    return x_;
  }

  double conductance() const { return x_; }
  double trapFill(int i) const { return fill_[static_cast<std::size_t>(i)]; }
  double sensitization() const { return sensitized_; }

private:
  double dt_ = 1.0 / 48000.0;
  double x_ = 0.0, sensitized_ = 0.0;
  std::array<double, kTraps> fill_{};
};

}
