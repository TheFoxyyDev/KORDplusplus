#pragma once

#include "analogpack/core/Dynamics.h"
#include "analogpack/core/LinearOversampler.h"
#include "analogpack/core/Smoother.h"
#include "analogpack/host/FactoryPreset.h"
#include "analogpack/host/EffectBase.h"
#include "analogpack/devices/fetcore/VuMeter.h"
#include "analogpack/devices/re78/Re78Channel.h"
#include "analogpack/devices/re78/Re78Control.h"

#include <array>
#include <atomic>

namespace analogpack {
class Re78Effect : public EffectBase {
public:
  explicit Re78Effect(PluginDescription desc);

  void prepare(const ProcessSetup& setup) override;
  void process(ProcessContext& ctx) override;
  void reset() override;
  std::string parameterText(int i) const override;
  float parameterValueAt(int i, float normalized) const override;
  int tailFrames() const override;
  int latencyFrames() const override { return dyn::kLinearLatency2x; }
  static std::vector<FactoryPreset> factoryPresets();

  enum Param {
    kInputA, kOutputA, kInputB, kOutputB,
    kAttack, kRelease, kRatio,
    kStereo,
    kMeter, kPeak,
    kPower,
    kAll,
    kMix,
    kParamCount
  };
  enum MeterSel { kMeterGr, kMeterPlus8, kMeterPlus4, kMeterSelCount };

  enum Meter { kNeedleA, kNeedleB, kGrA, kGrB, kMeterCount };
  int meterCount() const override { return kMeterCount; }
  MeterInfo meterInfo(int i) const override;
  float meterValue(int i) const override;
  int channels() const { return channels_.load(std::memory_order_relaxed); }

  re78::Controls controls() const;
  int ratioIndex() const;
  int meterSelection() const;
  bool peakMode() const { return param(kPeak) > 0.5f; }
  bool powered() const { return param(kPower) > 0.5f; }
  bool allButtons() const { return param(kAll) > 0.5f; }

  double controlVolts(int ch) const { return control_.volts(ch); }

private:
  struct Channel {
    re78::Channel circuit;
    fetcore::VuMeter meter;
    dyn::LinearOversampler2x os;
    dyn::DryDelay dry;
    double peakHold = 0.0;
  };

  std::array<Channel, 2> ch_{};
  re78::ControlVoltage control_;
  Smoother power_, mix_;
  bool fresh_ = true;
  double peakRise_ = 0.0, peakFall_ = 1.0;
  std::array<std::atomic<float>, kMeterCount> meters_{};
  std::atomic<int> channels_{2};
};

}
