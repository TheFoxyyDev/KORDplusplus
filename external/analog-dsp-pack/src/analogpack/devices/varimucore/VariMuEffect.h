#pragma once

#include "analogpack/core/Dynamics.h"
#include "analogpack/core/LinearOversampler.h"
#include "analogpack/host/EffectBase.h"
#include "analogpack/devices/fetcore/VuMeter.h"
#include "analogpack/devices/varimucore/VariMuCircuit.h"

#include <array>
#include <atomic>
#include <string>

namespace analogpack {
class VariMuEffect : public EffectBase {
public:
  enum Param {
    kInput, kVernier, kOutput, kSelector, kAttack, kRelease, kMeter, kPower, kLink, kMix, kPlateBal, kCathodeBal,
    kParamCount
  };
  enum MeterMode { kMeterInput, kMeterGr, kMeterOutput, kMeterCount };
  static constexpr int kInputSteps = 21;
  static constexpr float kAttackOffZone = 0.05f;

  static double inputAttDb(float n);
  static double outputAttDb(float n) { return 40.0 * (1.0 - static_cast<double>(n)); }
  static bool attackOff(float n) { return n < kAttackOffZone; }
  static float attackKnob(float n);
  static float attackScale(float n) { return 1.0f + 6.0f * attackKnob(n); }
  static float releaseScale(float n) { return 1.0f + 6.0f * n; }
  static float normalizedForAttackScale(float scale);
  static int meterOf(float n);

  VariMuEffect(PluginDescription desc, varimu::Model model);

  void prepare(const ProcessSetup& setup) override;
  void process(ProcessContext& ctx) override;
  void reset() override;
  std::string parameterText(int index) const override;
  float parameterValueAt(int index, float normalized) const override;

  int meterCount() const override { return 2; }
  MeterInfo meterInfo(int i) const override;
  float meterValue(int i) const override;

  varimu::Model model() const { return model_; }
  float needle() const { return vu_.deflection(); }
  float reductionDb() const { return gr_.load(std::memory_order_relaxed); }
  int oversampling() const { return factor_; }

  int latencyFrames() const override { return dyn::linearOversamplingLatency(factor_); }
  const varimu::Channel& channel(int i) const { return ch_[static_cast<std::size_t>(i & 1)]; }
  varimu::Controls controls() const;

private:

  void processChannels(float* left, float* right, int frames, bool link, float mix, bool meterInput,
                       float powerTarget);
  void resetChain();

  varimu::Model model_;
  std::array<varimu::Channel, 2> ch_{};
  struct Os {
    dyn::LinearOversampler2x first;
    dyn::LinearOversampler2xInner second;
    dyn::DryDelay dry;
  };
  std::array<Os, 2> os_{};
  fetcore::VuMeter vu_;
  int factor_ = 4;
  bool wasOn_ = true;

  static constexpr double kPowerFadeSeconds = 0.008;
  float fade_ = 1.0f;
  float fadeStep_ = 1.0f / 384.0f;
  std::atomic<float> gr_{0.0f};
};

}
