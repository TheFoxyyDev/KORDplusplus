#pragma once

#include "analogpack/core/Dynamics.h"
#include "analogpack/core/LinearOversampler.h"
#include "analogpack/core/Smoother.h"
#include "analogpack/host/FactoryPreset.h"
#include "analogpack/host/EffectBase.h"
#include "analogpack/devices/lacomp/LevelingAmp.h"

#include <array>
#include <atomic>
#include <vector>

namespace analogpack {
class LaCompEffect : public EffectBase {
public:
  static constexpr const char* kPluginId = "builtin:lacomp";

  enum Param { kPeakReduction, kGain, kLimit, kMeter, kPower, kEmphasis, kLink, kMix, kParamCount };
  enum MeterMode { kMeterOutput10, kMeterReduction, kMeterOutput4, kMeterModes };

  explicit LaCompEffect(PluginDescription desc);
  static std::vector<FactoryPreset> factoryPresets();

  static double gainOf(float n);
  static float gainDb(float n);
  static double r37Of(float n) { return static_cast<double>(n) * lacomp::kR37Max; }
  static float emphasisDb(float n);
  static int meterModeOf(float n);

  void prepare(const ProcessSetup& setup) override;
  void process(ProcessContext& ctx) override;
  void reset() override;
  int latencyFrames() const override { return dyn::kLinearLatency4x; }
  std::string parameterText(int index) const override;
  float parameterValueAt(int index, float normalized) const override;

  int meterCount() const override { return 2; }
  MeterInfo meterInfo(int index) const override;
  float meterValue(int index) const override;

  float gainReductionDb() const { return reduction_.load(std::memory_order_relaxed); }
  float outputDbm() const { return output_.load(std::memory_order_relaxed); }

  const lacomp::Leveler& leveler() const { return leveler_; }

private:
  static constexpr int kControlStep = 16;

  struct Channel {
    dyn::LinearOversampler2x os1;
    dyn::LinearOversampler2xInner os2;
    dyn::DryDelay dry;
    lacomp::OutputStage stage;
  };

  lacomp::Leveler leveler_;
  std::array<Channel, 2> ch_{};
  Smoother peak_, gain_, power_, r37_, mix_;
  bool fresh_ = true;
  std::atomic<float> reduction_{0.0f};
  std::atomic<float> output_{-100.0f};
};

}
