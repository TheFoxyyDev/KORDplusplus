#pragma once

#include "analogpack/core/Dynamics.h"
#include "analogpack/core/LinearOversampler.h"
#include "analogpack/core/Smoother.h"
#include "analogpack/host/FactoryPreset.h"
#include "analogpack/host/DryWet.h"
#include "analogpack/host/EffectBase.h"
#include "analogpack/host/EffectUtil.h"
#include "analogpack/devices/tubeeq/PassiveNetwork.h"
#include "analogpack/devices/tubeeq/TubeStage.h"

#include <array>
#include <vector>

namespace analogpack {
class TubeEqEffect : public EffectBase {
public:
  enum Param {
    kLowFreq, kLowBoost, kLowAtten,
    kHighFreq, kHighBoost, kBandwidth,
    kHighAttenFreq, kHighAtten,
    kDrive, kOutput, kEqIn,
    kParamCount
  };

  static constexpr int kMix = kParamCount;
  static constexpr float kMaxDriveDb = 24.0f;
  static constexpr float kOutputRangeDb = 12.0f;

  static int lowFreqOf(float n) { return fx::stepIndex(n, tubeeq::kLowFreqCount); }
  static int highFreqOf(float n) { return fx::stepIndex(n, tubeeq::kHighFreqCount); }
  static int highAttenFreqOf(float n) { return fx::stepIndex(n, tubeeq::kHighAttenFreqCount); }
  static float driveDb(float n) { return fx::linMap(n, 0.0f, kMaxDriveDb); }
  static float outputDb(float n) { return fx::linMap(n, -kOutputRangeDb, kOutputRangeDb); }

  static tubeeq::Controls controlsOf(const std::array<float, kParamCount>& values);

  explicit TubeEqEffect(PluginDescription desc);

  static std::vector<FactoryPreset> factoryPresets();

  void prepare(const ProcessSetup& setup) override;
  void process(ProcessContext& ctx) override;
  void reset() override;
  int latencyFrames() const override { return dyn::kLinearLatency4x; }
  std::string parameterText(int index) const override;
  float parameterValueAt(int index, float normalized) const override;

  bool frequencyResponse(const float* hz, float* db, int count) const override;

private:
  static constexpr int kPots = 5;
  static constexpr int kControlStep = 16;
  static constexpr float kFadeMs = 20.0f;
  static constexpr float kQuiet = 1e-7f;

  struct Channel {
    std::array<tubeeq::NetworkState, 2> net{};
    dyn::LinearOversampler2x os1;
    dyn::LinearOversampler2xInner os2;
    dyn::DryDelay dry;
    tubeeq::TubeStage tube;
  };

  std::array<tubeeq::PassiveNetwork, 2> net_{};
  std::array<Channel, 2> ch_{};
  std::array<Smoother, kPots> pots_{};
  Smoother drive_, output_, mix_;
  std::array<float, kPots> applied_{};
  int fadeLeft_ = 0, fadeLength_ = 1;
  int quietBlocks_ = 0;
  int quietFrames_ = 0;
  bool idle_ = false;
  double makeup_ = 1.0;
  bool fresh_ = true;
};

}
