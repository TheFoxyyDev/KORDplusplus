#pragma once

#include <algorithm>
#include <cmath>

namespace analogpack {
class Smoother {
public:
  void prepare(double sampleRate, float timeMs) {
    const double samples = std::max(1.0, static_cast<double>(timeMs) * 0.001 * sampleRate);
    coeff_ = static_cast<float>(std::exp(-1.0 / samples));
  }

  void reset(float v) {
    current_ = v;
    target_ = v;
  }

  void setTarget(float v) { target_ = v; }
  float target() const { return target_; }
  float current() const { return current_; }

  float next() {
    current_ = target_ + (current_ - target_) * coeff_;
    return current_;
  }

  float advance(int n) {
    if (n <= 0) return current_;
    current_ = target_ + (current_ - target_) * std::pow(coeff_, static_cast<float>(n));
    if (settled()) current_ = target_;
    return current_;
  }

  bool settled(float eps = 1e-5f) const { return std::fabs(current_ - target_) <= eps; }

private:
  float coeff_ = 0.0f;
  float current_ = 0.0f;
  float target_ = 0.0f;
};

}
