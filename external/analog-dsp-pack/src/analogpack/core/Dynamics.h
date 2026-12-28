#pragma once

#include "analogpack/core/Denormals.h"
#include "analogpack/core/FastMath.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace analogpack::dyn {
inline float timeCoeff(float ms, double sampleRate) {
  const double samples = std::max(1.0, static_cast<double>(ms) * 0.001 * sampleRate);
  return static_cast<float>(std::exp(-1.0 / samples));
}

inline float toDb(float amplitude) { return 20.0f * fmath::log10f(amplitude + 1e-9f); }

inline float toGain(float db) { return fmath::expf(db * 0.11512925465f); }

inline float gainCurve(float levelDb, float thresholdDb, float ratio, float kneeDb) {
  const float over = levelDb - thresholdDb;
  const float slope = 1.0f / std::max(1.0f, ratio) - 1.0f;
  if (kneeDb > 0.0f && std::fabs(over) <= kneeDb * 0.5f) {
    const float x = over + kneeDb * 0.5f;
    return slope * x * x / (2.0f * kneeDb);
  }
  return over > 0.0f ? slope * over : 0.0f;
}

class PeakFollower {
public:
  void reset() { env_ = 0.0f; }
  float process(float rectified, float attack, float release) {
    env_ = rectified + (env_ - rectified) * (rectified > env_ ? attack : release);
    return env_;
  }
  float value() const { return env_; }
  void flush() { env_ = flushDenormal(env_); }

private:
  float env_ = 0.0f;
};

class RmsDetector {
public:
  void prepare(double sampleRate, float windowMs) { coeff_ = timeCoeff(windowMs, sampleRate); }
  void reset() { meanSquare_ = 0.0f; }
  float process(float x) {
    const float sq = x * x;
    meanSquare_ = sq + (meanSquare_ - sq) * coeff_;
    return std::sqrt(meanSquare_);
  }
  void flush() { meanSquare_ = flushDenormal(meanSquare_); }

private:
  float coeff_ = 0.0f;
  float meanSquare_ = 0.0f;
};

class Ballistics {
public:
  void reset() { env_ = 0.0f; }
  float process(float targetDb, float attack, float release) {
    env_ = targetDb + (env_ - targetDb) * (targetDb < env_ ? attack : release);
    return env_;
  }
  float value() const { return env_; }
  void flush() { env_ = flushDenormal(env_); }

private:
  float env_ = 0.0f;
};

class DualBallistics {
public:
  void reset() {
    fast_.reset();
    slow_.reset();
  }
  float process(float targetDb, float attackFast, float releaseFast, float attackSlow, float releaseSlow,
                float slowShare = 1.0f) {
    const float f = fast_.process(targetDb, attackFast, releaseFast);
    const float s = slow_.process(targetDb, attackSlow, releaseSlow);
    return (1.0f - slowShare) * f + slowShare * std::min(f, s);
  }
  void flush() {
    fast_.flush();
    slow_.flush();
  }

private:
  Ballistics fast_, slow_;
};

class BiasedTanh {
public:
  void set(float drive, float bias) {
    drive_ = std::max(drive, 1e-3f);
    bias_ = bias;
    offset_ = std::tanh(bias);
    norm_ = 1.0f / (drive_ * (1.0f - offset_ * offset_));
  }
  float operator()(float x) const { return (std::tanh(x * drive_ + bias_) - offset_) * norm_; }

private:
  float drive_ = 1.0f, bias_ = 0.0f, offset_ = 0.0f, norm_ = 1.0f;
};

class DcBlocker {
public:
  void prepare(double sampleRate) { r_ = 1.0 - 2.0 * 3.14159265358979 * 5.0 / std::max(8000.0, sampleRate); }
  void reset() { x1_ = y1_ = 0.0; }
  float process(float in) {
    const double x = in;
    const double y = x - x1_ + r_ * y1_;
    x1_ = x;
    y1_ = y;
    return static_cast<float>(y);
  }
  void flush() {
    if (std::fabs(y1_) < 1e-25) y1_ = 0.0;
  }

private:
  double r_ = 0.999, x1_ = 0.0, y1_ = 0.0;
};

class Halfband {
public:
  void reset() {
    for (Allpass& a : a_) a = {};
    for (Allpass& b : b_) b = {};
    oldB_ = 0.0f;
  }
  float process(float x) {
    float a = x, b = x;
    for (std::size_t i = 0; i < kStages; ++i) {
      a = a_[i].process(a, kA[i]);
      b = b_[i].process(b, kB[i]);
    }
    const float y = 0.5f * (a + oldB_);
    oldB_ = b;
    return y;
  }

private:
  static constexpr std::size_t kStages = 3;
  static constexpr std::array<float, kStages> kA{0.06029739095712437f, 0.4125907203610563f, 0.7727156537429234f};
  static constexpr std::array<float, kStages> kB{0.21597144456092948f, 0.6043586264658363f, 0.9238861386532906f};

  struct Allpass {
    float x1 = 0.0f, x2 = 0.0f, y1 = 0.0f, y2 = 0.0f;
    float process(float x, float c) {
      const float y = x2 + (x - y2) * c;
      x2 = x1;
      x1 = x;
      y2 = y1;
      y1 = y;
      return y;
    }
  };

  std::array<Allpass, kStages> a_{}, b_{};
  float oldB_ = 0.0f;
};

class Oversampler2x {
public:
  void reset() {
    up_.reset();
    down_.reset();
  }
  void up(float x, float& a, float& b) {
    a = up_.process(2.0f * x);
    b = up_.process(0.0f);
  }
  float down(float a, float b) {
    down_.process(a);
    return down_.process(b);
  }

private:
  Halfband up_, down_;
};

class OversampledDry {
public:
  void reset() {
    first_.reset();
    second_.reset();
  }
  float process2x(float x) {
    float a = 0.0f, b = 0.0f;
    first_.up(x, a, b);
    return first_.down(a, b);
  }
  float process4x(float x) {
    float a = 0.0f, b = 0.0f, a0 = 0.0f, a1 = 0.0f, b0 = 0.0f, b1 = 0.0f;
    first_.up(x, a, b);
    second_.up(a, a0, a1);
    second_.up(b, b0, b1);
    const float da = second_.down(a0, a1);
    const float db = second_.down(b0, b1);
    return first_.down(da, db);
  }

private:
  Oversampler2x first_, second_;
};

template <int Factor>
class OnDemandDry {
  static_assert(Factor == 2 || Factor == 4, "OnDemandDry: Faktor 2 oder 4");

public:
  static constexpr int kHistory = 512;

  void reset() {
    twin_.reset();
    history_.fill(0.0f);
    pos_ = 0;
    on_ = false;
  }
  bool on() const { return on_; }
  template <class Sink>
  void setOn(bool on, Sink&& sink) {
    if (on && !on_) {
      twin_.reset();
      for (int i = 0; i < kHistory; ++i) sink(step(history_[static_cast<std::size_t>((pos_ + i) & kMask)]));
    }
    on_ = on;
  }
  void setOn(bool on) {
    setOn(on, [](float) {});
  }

  float process(float x) {
    history_[static_cast<std::size_t>(pos_)] = x;
    pos_ = (pos_ + 1) & kMask;
    return on_ ? step(x) : x;
  }

private:
  static constexpr int kMask = kHistory - 1;
  float step(float x) {
    if constexpr (Factor == 4) return twin_.process4x(x);
    else return twin_.process2x(x);
  }
  OversampledDry twin_;
  std::array<float, kHistory> history_{};
  int pos_ = 0;
  bool on_ = false;
};

class SlidingMin {
public:
  void prepare(int window) {
    window_ = static_cast<std::uint64_t>(std::max(1, window));
    std::size_t size = 2;
    while (size < window_ + 1) size <<= 1;
    values_.assign(size, 1.0f);
    stamps_.assign(size, 0);
    mask_ = size - 1;
    reset();
  }
  void reset() { head_ = tail_ = count_ = 0; }
  float push(float v) {
    while (tail_ > head_ && values_[(tail_ - 1) & mask_] >= v) --tail_;
    values_[tail_ & mask_] = v;
    stamps_[tail_ & mask_] = count_;
    ++tail_;
    while (stamps_[head_ & mask_] + window_ <= count_) ++head_;
    ++count_;
    return values_[head_ & mask_];
  }

private:
  std::vector<float> values_;
  std::vector<std::uint64_t> stamps_;
  std::uint64_t window_ = 1, mask_ = 0, head_ = 0, tail_ = 0, count_ = 0;
};

class MovingAverage {
public:
  void prepare(int length) {
    buffer_.assign(static_cast<std::size_t>(std::max(1, length)), 0.0f);
    reset(0.0f);
  }
  void reset(float fill) {
    std::fill(buffer_.begin(), buffer_.end(), fill);
    sum_ = static_cast<double>(fill) * static_cast<double>(buffer_.size());
    pos_ = 0;
  }
  float push(float v) {
    sum_ += static_cast<double>(v) - static_cast<double>(buffer_[pos_]);
    buffer_[pos_] = v;
    if (++pos_ >= buffer_.size()) pos_ = 0;
    return static_cast<float>(sum_ / static_cast<double>(buffer_.size()));
  }

private:
  std::vector<float> buffer_;
  double sum_ = 0.0;
  std::size_t pos_ = 0;
};

}
