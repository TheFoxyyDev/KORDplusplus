#pragma once
// Fixed parameter list with atomic, normalised values: any thread writes, the audio thread reads without locks.

#include "analogpack/host/AudioProcessor.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include <utility>
#include <vector>

namespace analogpack {

class ParameterBank {
public:
  explicit ParameterBank(std::vector<ParameterInfo> infos)
      : infos_(std::move(infos)), values_(std::make_unique<std::atomic<float>[]>(infos_.size())) {
    for (std::size_t i = 0; i < infos_.size(); ++i) values_[i].store(infos_[i].defaultValue);
  }

  int count() const { return static_cast<int>(infos_.size()); }
  const ParameterInfo& info(int i) const { return infos_[static_cast<std::size_t>(i)]; }

  float get(int i) const { return valid(i) ? values_[static_cast<std::size_t>(i)].load(std::memory_order_relaxed) : 0.0f; }
  void set(int i, float normalized) {
    if (!valid(i)) return;
    const int steps = infos_[static_cast<std::size_t>(i)].steps;
    float v = std::clamp(normalized, 0.0f, 1.0f);
    if (steps > 1) v = std::round(v * static_cast<float>(steps - 1)) / static_cast<float>(steps - 1);
    values_[static_cast<std::size_t>(i)].store(v, std::memory_order_relaxed);
  }

private:
  bool valid(int i) const { return i >= 0 && i < count(); }

  std::vector<ParameterInfo> infos_;
  std::unique_ptr<std::atomic<float>[]> values_;
};

class EffectBase : public AudioProcessor {
public:
  EffectBase(PluginDescription desc, std::vector<ParameterInfo> params)
      : desc_(std::move(desc)), params_(std::move(params)) {}

  const PluginDescription& description() const override { return desc_; }
  int parameterCount() const override { return params_.count(); }
  ParameterInfo parameterInfo(int i) const override { return params_.info(i); }
  float parameter(int i) const override { return params_.get(i); }
  void writeParameter(int i, float v) override { params_.set(i, v); }

protected:
  float param(int i) const { return params_.get(i); }
  void storeSetup(const ProcessSetup& setup) {
    sampleRate_ = setup.sampleRate > 0.0 ? setup.sampleRate : 48000.0;
    maxBlock_ = setup.maxBlockFrames > 0 ? setup.maxBlockFrames : 2048;
  }

  PluginDescription desc_;
  ParameterBank params_;
  double sampleRate_ = 48000.0;
  int maxBlock_ = 2048;
};

}  // namespace analogpack
