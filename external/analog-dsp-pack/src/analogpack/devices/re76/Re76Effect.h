#pragma once

#include "analogpack/core/Dynamics.h"
#include "analogpack/core/LinearOversampler.h"
#include "analogpack/host/FactoryPreset.h"
#include "analogpack/host/EffectBase.h"
#include "analogpack/devices/fetcore/VuMeter.h"
#include "analogpack/devices/re76/Re76Circuit.h"

#include <array>
#include <atomic>
#include <vector>

namespace analogpack {
class Re76Effect : public EffectBase {
public:
  static constexpr const char* kPluginId = "builtin:re76";
  enum Param { kInput, kOutput, kAttack, kRelease, kRatio, kMeter, kLink, kMix, kParamCount };
  static constexpr int kRatioSteps = 6;

  static constexpr float kAttackOffZone = 0.05f;

  static bool attackOff(float n) { return n < kAttackOffZone; }
  static float attackKnob(float n);
  static float attackScale(float n) { return 1.0f + 6.0f * attackKnob(n); }
  static float releaseScale(float n) { return 1.0f + 6.0f * n; }
  static int ratioOf(float n);
  static float ratioNormalized(int ratio);
  static int meterOf(float n);
  static float normalizedForAttackScale(float scale);

  explicit Re76Effect(PluginDescription desc);
  static std::vector<FactoryPreset> factoryPresets();

  void prepare(const ProcessSetup& setup) override;
  void process(ProcessContext& ctx) override;
  void reset() override;

  int latencyFrames() const override { return dyn::linearOversamplingLatency(factor_); }
  std::string parameterText(int index) const override;
  float parameterValueAt(int index, float normalized) const override;

  int meterCount() const override { return 2; }
  MeterInfo meterInfo(int i) const override;
  float meterValue(int i) const override;

  float needle() const { return vu_.deflection(); }
  float reductionDb() const { return gr_.load(std::memory_order_relaxed); }
  int oversampling() const { return factor_; }

private:
  void processChannels(float* left, float* right, int frames, bool link, float mix);
  void resetChain();

  std::array<re76::Channel, 2> ch_{};
  struct Os {
    dyn::LinearOversampler2x first;
    dyn::LinearOversampler2xInner second;
    dyn::DryDelay dry;
  };
  std::array<Os, 2> os_{};
  fetcore::VuMeter vu_;
  int factor_ = 4;
  bool wasOn_ = true;
  std::atomic<float> gr_{0.0f};
};

}
