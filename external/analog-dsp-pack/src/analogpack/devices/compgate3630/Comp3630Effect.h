#pragma once

#include "analogpack/core/Dynamics.h"
#include "analogpack/core/LinearOversampler.h"
#include "analogpack/core/Smoother.h"
#include "analogpack/host/EffectBase.h"
#include "analogpack/devices/compgate3630/Circuit3630.h"

#include <array>
#include <atomic>

namespace analogpack {
class Comp3630Effect : public EffectBase {
public:
  explicit Comp3630Effect(PluginDescription desc);

  void prepare(const ProcessSetup& setup) override;
  void process(ProcessContext& ctx) override;
  void reset() override;
  std::string parameterText(int i) const override;
  int tailFrames() const override;
  int latencyFrames() const override { return dyn::kLinearLatency2x; }
  bool acceptsSidechain() const override { return true; }

  enum Param {
    kThreshold, kRatio, kAttack, kRelease, kGain,
    kGateThreshold, kGateRate,
    kPeak, kSoftKnee, kBypass, kLink, kLevel,
    kMonitorOutput,
    kMix,
    kParamCount
  };

  enum Meter { kGrA, kGrB, kInA, kInB, kOutA, kOutB, kGateA, kGateB, kMeterCount };
  int meterCount() const override { return kMeterCount; }
  MeterInfo meterInfo(int i) const override;
  float meterValue(int i) const override;

  bool sidechainActive() const { return sidechainActive_.load(std::memory_order_relaxed); }
  int channels() const { return channels_.load(std::memory_order_relaxed); }

  static constexpr double kVoltsFullScale = 8.724;
  static constexpr double kMinusTenGain = 1.0 / 0.26190476190476;

  c3630::Knobs knobs() const;

private:
  struct Channel {
    c3630::Rms2252 rms;
    c3630::GateInput gate;
    c3630::Control control;
    c3630::AudioPath audio;
    dyn::LinearOversampler2x os, upSc;
    dyn::DryDelay dry;
    double inPeak = 0.0, outPeak = 0.0;
  };

  void clearMeters();

  std::array<Channel, 2> ch_{};
  c3630::Rms2252 linked_;
  Smoother mix_;
  bool fresh_ = true;
  mutable std::array<std::atomic<float>, kMeterCount> meters_{};
  std::atomic<bool> sidechainActive_{false};
  std::atomic<int> channels_{2};
};

}
