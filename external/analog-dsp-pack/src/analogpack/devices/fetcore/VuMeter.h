#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>

namespace analogpack::fetcore {
class VuMeter {
public:
  enum Mode { kGainReduction, kPlus8, kPlus4, kOff, kModeCount };

  static constexpr double kRiseSeconds = 0.3;
  static constexpr double kDamping = 0.78;
  static constexpr double kSineAverageToRms = 1.1107207345;

  void prepare(double sampleRate) {
    rate_ = std::max(1.0, sampleRate);

    omega_ = 4.6 / (kDamping * kRiseSeconds);
    reset();
  }
  void reset() {
    pos_ = vel_ = 0.0;
    sum_ = 0.0;
    count_ = 0;
    value_.store(0.0f, std::memory_order_relaxed);
  }

  void feed(double volts) {
    sum_ += std::fabs(volts);
    ++count_;
  }

  void advance(int mode, double gainReductionDb, int frames) {
    double target = 0.0;
    if (mode == kGainReduction) {
      target = std::pow(10.0, -std::max(0.0, gainReductionDb) / 20.0);
    } else if (mode == kPlus8 || mode == kPlus4) {
      const double average = count_ > 0 ? sum_ / count_ : 0.0;
      const double reference = 0.7746 * std::pow(10.0, (mode == kPlus8 ? 8.0 : 4.0) / 20.0);
      target = average * kSineAverageToRms / reference;
    }
    sum_ = 0.0;
    count_ = 0;

    const double dt = 1.0 / rate_;
    const int steps = std::max(1, frames);
    const double sub = steps > 64 ? static_cast<double>(steps) / 64.0 : 1.0;
    const int loops = steps > 64 ? 64 : steps;
    const double h = dt * sub;
    for (int i = 0; i < loops; ++i) {
      vel_ += h * (omega_ * omega_ * (target - pos_) - 2.0 * kDamping * omega_ * vel_);
      pos_ += h * vel_;
    }

    if (pos_ < 0.0) { pos_ = 0.0; vel_ = std::max(0.0, vel_); }
    if (pos_ > 1.6) { pos_ = 1.6; vel_ = std::min(0.0, vel_); }
    value_.store(static_cast<float>(pos_), std::memory_order_relaxed);
  }

  float deflection() const { return value_.load(std::memory_order_relaxed); }

  static double deflectionToVu(double d) { return 20.0 * std::log10(std::max(1e-6, d)); }

private:
  double rate_ = 48000.0, omega_ = 20.0;
  double pos_ = 0.0, vel_ = 0.0;
  double sum_ = 0.0;
  int count_ = 0;
  std::atomic<float> value_{0.0f};
};

}
