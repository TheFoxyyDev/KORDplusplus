#pragma once

#include <array>
#include <cstddef>

namespace analogpack::dyn {
namespace detail {
template <int K>
struct HalfbandTaps;
template <>
struct HalfbandTaps<16> {
  static constexpr std::array<float, 16> kValue{
      0.317246418f,  -0.102928587f,  0.0584887223f,  -0.0384744719f,   0.0267705765f,   -0.0190065521f,
      0.0135095541f, -0.00949484312f, 0.00653455455f, -0.00436367736f, 0.00279894801f,  -0.00170214069f,
      0.000962841369f, -0.000490348727f, 0.000209911717f, -6.09056292e-05f};
};
template <>
struct HalfbandTaps<6> {
  static constexpr std::array<float, 6> kValue{0.308571941f,   -0.0799250651f, 0.0282019345f,
                                               -0.00835986481f, 0.00157872725f, -6.76729906e-05f};
};

template <int K>
class History {
public:
  static constexpr int kSize = K <= 8 ? 16 : 32;
  static_assert(kSize >= 2 * K, "History zu kurz");
  void reset() {
    values_.fill(0.0f);
    pos_ = 0;
  }
  void push(float v) {
    pos_ = (pos_ + 1) & (kSize - 1);
    values_[static_cast<std::size_t>(pos_)] = v;
    values_[static_cast<std::size_t>(pos_ + kSize)] = v;
  }
  float at(int k) const { return values_[static_cast<std::size_t>(pos_ + kSize - k)]; }

  float fold() const {
    const std::array<float, K>& taps = HalfbandTaps<K>::kValue;
    float sum = 0.0f;
    for (int j = 0; j < K; ++j) sum += taps[static_cast<std::size_t>(j)] * (at(K - 1 - j) + at(K + j));
    return sum;
  }

private:
  std::array<float, 2 * kSize> values_{};
  int pos_ = 0;
};

}

template <int K, bool Inner>
class LinearHalfbandOversampler {
public:

  static constexpr int kLatency = Inner ? 2 * K : 2 * K - 1;

  void reset() {
    in_.reset();
    evenOut_.reset();
    oddOut_.reset();
    held_ = 0.0f;
  }

  void up(float x, float& a, float& b) {
    if constexpr (Inner) {
      const float delayed = held_;
      held_ = x;
      x = delayed;
    }
    in_.push(x);
    a = 2.0f * in_.fold();
    b = in_.at(K - 1);
  }

  float down(float a, float b) {
    evenOut_.push(a);
    oddOut_.push(b);
    return evenOut_.fold() + 0.5f * oddOut_.at(K);
  }

private:
  detail::History<K> in_, evenOut_, oddOut_;
  float held_ = 0.0f;
};

using LinearOversampler2x = LinearHalfbandOversampler<16, false>;
using LinearOversampler2xInner = LinearHalfbandOversampler<6, true>;

inline constexpr int kLinearLatency2x = LinearOversampler2x::kLatency;
inline constexpr int kLinearLatency4x = LinearOversampler2x::kLatency + LinearOversampler2xInner::kLatency / 2;
constexpr int linearOversamplingLatency(int factor) {
  return factor >= 4 ? kLinearLatency4x : (factor == 2 ? kLinearLatency2x : 0);
}

class DryDelay {
public:
  static constexpr int kMax = 511;
  void setDelay(int samples) { delay_ = samples < 0 ? 0 : (samples > kMax ? kMax : samples); }
  int delay() const { return delay_; }
  void reset() {
    ring_.fill(0.0f);
    pos_ = 0;
  }
  float process(float x) {
    ring_[static_cast<std::size_t>(pos_)] = x;
    const float y = ring_[static_cast<std::size_t>((pos_ - delay_) & (kSize - 1))];
    pos_ = (pos_ + 1) & (kSize - 1);
    return y;
  }

private:
  static constexpr int kSize = kMax + 1;
  std::array<float, kSize> ring_{};
  int pos_ = 0, delay_ = 0;
};

}
