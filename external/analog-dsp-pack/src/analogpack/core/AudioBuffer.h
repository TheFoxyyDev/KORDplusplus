#pragma once

#include <algorithm>
#include <array>
#include <cstddef>

namespace analogpack {
struct AudioBuffer {
  static constexpr int kMaxChannels = 2;

  std::array<float*, kMaxChannels> channels{};
  int numChannels = 0;
  int frames = 0;

  float* channel(int c) const { return channels[static_cast<std::size_t>(c)]; }

  void clear() const {
    for (int c = 0; c < numChannels; ++c) std::fill_n(channel(c), frames, 0.0f);
  }

  AudioBuffer slice(int offset, int count) const {
    AudioBuffer b;
    b.numChannels = numChannels;
    b.frames = count;
    for (int c = 0; c < numChannels; ++c) b.channels[static_cast<std::size_t>(c)] = channel(c) + offset;
    return b;
  }

  void addFrom(const AudioBuffer& other, float gain = 1.0f) const {
    const int n = std::min(frames, other.frames);
    for (int c = 0; c < std::min(numChannels, other.numChannels); ++c) {
      float* dst = channel(c);
      const float* src = other.channel(c);
      for (int i = 0; i < n; ++i) dst[i] += src[i] * gain;
    }
  }
};

template <int MaxFrames>
struct StereoBlock {
  std::array<float, MaxFrames> left{};
  std::array<float, MaxFrames> right{};

  AudioBuffer view(int frames) {
    AudioBuffer b;
    b.numChannels = 2;
    b.frames = frames;
    b.channels[0] = left.data();
    b.channels[1] = right.data();
    return b;
  }
};

}
