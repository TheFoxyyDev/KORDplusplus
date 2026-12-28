#pragma once

#include "analogpack/core/AudioBuffer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace analogpack::fx {
class DryWet {
public:
  static constexpr int kMaxChannels = 2;

  void prepare(int maxBlock, int maxLatency, double sampleRate = 48000.0) {
    std::size_t size = 1;
    const auto need = static_cast<std::size_t>(std::max(1, maxBlock) + std::max(0, maxLatency) + 1);
    while (size < need) size <<= 1;
    for (std::vector<float>& r : ring_) r.assign(size, 0.0f);
    mask_ = size - 1;
    write_ = 0;
    smoothK_ = 1.0f - std::exp(-1.0f / (0.01f * static_cast<float>(sampleRate > 0.0 ? sampleRate : 48000.0)));
  }

  void reset() {
    for (std::vector<float>& r : ring_) std::fill(r.begin(), r.end(), 0.0f);
    write_ = 0;
    fresh_ = true;
  }

  void capture(const AudioBuffer& a, int latency) {
    if (ring_[0].empty()) return;
    blockStart_ = write_;
    latency_ = std::clamp(latency, 0, static_cast<int>(mask_) - a.frames);
    channels_ = std::min(a.numChannels, kMaxChannels);
    for (int ch = 0; ch < channels_; ++ch) {
      const float* in = a.channel(ch);
      std::vector<float>& r = ring_[static_cast<std::size_t>(ch)];
      for (int f = 0; f < a.frames; ++f) r[(blockStart_ + static_cast<std::size_t>(f)) & mask_] = in[f];
    }
    write_ = (blockStart_ + static_cast<std::size_t>(std::max(0, a.frames))) & mask_;
  }

  void replaceDry(int start, const float* left, const float* right, int n) {
    if (ring_[0].empty() || channels_ < 2) return;
    for (int f = 0; f < n; ++f) {
      const std::size_t at = (blockStart_ + static_cast<std::size_t>(start + f)) & mask_;
      ring_[0][at] = left[f];
      ring_[1][at] = right[f];
    }
  }

  static double responseDb(double wetDb, float mix) {
    const double m = std::clamp(static_cast<double>(mix), 0.0, 1.0);
    if (m >= 1.0) return wetDb;
    const double mixed = (1.0 - m) + m * std::pow(10.0, wetDb / 20.0);
    return 20.0 * std::log10(std::max(1e-9, mixed));
  }

  void apply(AudioBuffer& a, float mix) {
    const float target = std::clamp(mix, 0.0f, 1.0f);
    if (fresh_) {
      mix_ = target;
      fresh_ = false;
    }
    if (ring_[0].empty() || latency_ < 0 || a.frames <= 0) return;
    if (mix_ >= 0.9999f && target >= 0.9999f) {
      mix_ = 1.0f;
      return;
    }
    const int channels = std::min(std::min(a.numChannels, kMaxChannels), channels_);
    float m = mix_;
    for (int f = 0; f < a.frames; ++f) {
      m += (target - m) * smoothK_;
      const std::size_t at = (blockStart_ + static_cast<std::size_t>(f) - static_cast<std::size_t>(latency_)) & mask_;
      for (int ch = 0; ch < channels; ++ch) {
        float& out = a.channel(ch)[f];
        out = ring_[static_cast<std::size_t>(ch)][at] + m * (out - ring_[static_cast<std::size_t>(ch)][at]);
      }
    }
    mix_ = m;
  }

private:
  std::array<std::vector<float>, kMaxChannels> ring_;
  std::size_t mask_ = 0, write_ = 0, blockStart_ = 0;
  int latency_ = -1;
  int channels_ = 0;
  float mix_ = 1.0f;
  float smoothK_ = 0.002f;
  bool fresh_ = true;
};

}
