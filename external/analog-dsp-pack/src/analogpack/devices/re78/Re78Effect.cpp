#include "analogpack/devices/re78/Re78Effect.h"

#include "analogpack/core/Denormals.h"
#include "analogpack/host/EffectUtil.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace analogpack {
namespace {
int stepIndex(float v, int steps) { return std::clamp(static_cast<int>(std::lround(v * (steps - 1))), 0, steps - 1); }

const float kInputDefault = static_cast<float>(re78::potPosition(24.0));
const float kOutputDefault = static_cast<float>(re78::potPosition(21.0));

constexpr double kPeakRiseSeconds = 470.0 * 0.15e-6;
constexpr double kPeakFallSeconds = 10e6 * 0.15e-6;

constexpr double kPeakToMeter = 1.0 / std::numbers::pi;

}

Re78Effect::Re78Effect(PluginDescription desc)
    : EffectBase(std::move(desc),
                 {
                     {"input_a", "Input A", "dB", kInputDefault, 0},
                     {"output_a", "Output A", "dB", kOutputDefault, 0},
                     {"input_b", "Input B", "dB", kInputDefault, 0},
                     {"output_b", "Output B", "dB", kOutputDefault, 0},
                     {"attack", "Attack", "", 0.5f, 0},
                     {"release", "Release", "", 0.5f, 0},
                     {"ratio", "Ratio", "", 1.0f / 3.0f, re78::kRatioCount},
                     {"stereo", "Stereo", "", 1.0f, 2},
                     {"meter", "Meter", "", 0.0f, kMeterSelCount},
                     {"peak", "Peak/Avg", "", 0.0f, 2},
                     {"power", "Power", "", 1.0f, 2},
                     {"all", "All keys", "", 0.0f, 2},
                     {"mix", "Mix", "%", 1.0f, 0},
                 }) {
  for (auto& m : meters_) m.store(0.0f, std::memory_order_relaxed);
}

re78::Controls Re78Effect::controls() const {
  re78::Controls c;
  c.ratio = allButtons() ? re78::kAllButtons : ratioIndex();
  c.attack = param(kAttack);
  c.release = param(kRelease);
  c.stereo = param(kStereo) > 0.5f;
  return c;
}

int Re78Effect::ratioIndex() const { return stepIndex(param(kRatio), re78::kRatioCount); }
int Re78Effect::meterSelection() const { return stepIndex(param(kMeter), kMeterSelCount); }

void Re78Effect::prepare(const ProcessSetup& setup) {
  storeSetup(setup);
  const double os = 2.0 * sampleRate_;
  for (Channel& c : ch_) {
    c.circuit.prepare(os);
    c.meter.prepare(os);
  }
  control_.prepare(os);
  power_.prepare(os, 10.0f);
  mix_.prepare(os, 20.0f);
  peakRise_ = 1.0 - std::exp(-1.0 / (kPeakRiseSeconds * os));
  peakFall_ = std::exp(-1.0 / (kPeakFallSeconds * os));
  for (Channel& c : ch_) c.dry.setDelay(dyn::kLinearLatency2x);
  reset();
}

void Re78Effect::reset() {
  for (Channel& c : ch_) {
    c.circuit.reset();
    c.meter.reset();
    c.os.reset();
    c.dry.reset();
    c.peakHold = 0.0;
  }
  control_.reset();
  fresh_ = true;
  for (auto& m : meters_) m.store(0.0f, std::memory_order_relaxed);
}

int Re78Effect::tailFrames() const {
  return static_cast<int>(0.05 * sampleRate_);
}

void Re78Effect::process(ProcessContext& ctx) {
  ScopedNoDenormals noDenormals;
  AudioBuffer& a = ctx.audio;
  if (a.frames <= 0 || a.numChannels <= 0) return;

  const int n = std::min(a.numChannels, 2);
  channels_.store(n, std::memory_order_relaxed);
  re78::Controls c = controls();
  if (n < 2) c.stereo = false;
  control_.setControls(c);
  ch_[0].circuit.setPots(param(kInputA), param(kOutputA));
  ch_[1].circuit.setPots(param(kInputB), param(kOutputB));
  const bool on = powered();
  power_.setTarget(on ? 1.0f : 0.0f);
  mix_.setTarget(std::clamp(param(kMix), 0.0f, 1.0f));
  if (fresh_) {
    power_.reset(power_.target());
    mix_.reset(mix_.target());
    fresh_ = false;
  }

  for (Smoother* s : {&power_, &mix_}) {
    if (s->target() <= 0.0f && s->settled(1e-6f)) s->reset(0.0f);
    if (s->target() >= 1.0f && s->settled(1e-4f)) s->reset(1.0f);
  }
  const bool peak = peakMode();
  const double vfs = re78::voltsFullScale();
  const double toDigital = 1.0 / vfs;

  for (int k = 0; k < a.frames; ++k) {
    float xs[2][2] = {}, ys[2][2] = {};
    for (int ci = 0; ci < n; ++ci) ch_[static_cast<std::size_t>(ci)].os.up(a.channel(ci)[k], xs[ci][0], xs[ci][1]);
    float wet = 1.0f;
    for (int o = 0; o < 2; ++o) {
      wet = power_.next() * mix_.next();
      double pre[2] = {};
      for (int ci = 0; ci < n; ++ci)
        pre[ci] = ch_[static_cast<std::size_t>(ci)].circuit.toPreamp(static_cast<double>(xs[ci][o]) * vfs,
                                                                     control_.volts(ci));
      control_.step(pre, n);
      for (int ci = 0; ci < n; ++ci) {
        Channel& chn = ch_[static_cast<std::size_t>(ci)];
        const double out = chn.circuit.toOutput(pre[ci]);
        const double mag = std::fabs(out);
        chn.peakHold = mag > chn.peakHold ? chn.peakHold + (mag - chn.peakHold) * peakRise_ : chn.peakHold * peakFall_;
        chn.meter.feed(peak ? chn.peakHold * kPeakToMeter : out);
        ys[ci][o] = static_cast<float>(out * toDigital);
      }
    }
    for (int ci = 0; ci < n; ++ci) {
      Channel& chn = ch_[static_cast<std::size_t>(ci)];

      const float y = chn.os.down(ys[ci][0], ys[ci][1]);
      const float dry = chn.dry.process(a.channel(ci)[k]);
      a.channel(ci)[k] = dry * (1.0f - wet) + y * wet;
    }
  }

  const int sel = meterSelection();
  for (int ci = 0; ci < 2; ++ci) {
    Channel& chn = ch_[static_cast<std::size_t>(std::min(ci, n - 1))];
    const double vc = control_.volts(ci);
    if (ci < n) {
      int mode = fetcore::VuMeter::kOff;
      double grDb = 0.0;
      if (on && sel == kMeterGr) {
        mode = fetcore::VuMeter::kGainReduction;
        grDb = chn.circuit.reductionDb(vc);
      } else if (on) {
        mode = sel == kMeterPlus8 ? fetcore::VuMeter::kPlus8 : fetcore::VuMeter::kPlus4;
      }
      chn.meter.advance(mode, grDb, 2 * a.frames);
    }
    const auto i = static_cast<std::size_t>(ci);
    meters_[kNeedleA + i].store(chn.meter.deflection(), std::memory_order_relaxed);
    meters_[kGrA + i].store(on ? static_cast<float>(chn.circuit.reductionDb(vc)) : 0.0f, std::memory_order_relaxed);
  }
}

MeterInfo Re78Effect::meterInfo(int i) const {
  switch (i) {
    case kNeedleA: return {"needle_a", "Needle A", "", 0.0f, 1.6f, false};
    case kNeedleB: return {"needle_b", "Needle B", "", 0.0f, 1.6f, false};
    case kGrA: return {"gr_a", "Reduction A", "dB", 0.0f, 30.0f, true};
    case kGrB: return {"gr_b", "Reduction B", "dB", 0.0f, 30.0f, true};
    default: return {};
  }
}

float Re78Effect::meterValue(int i) const {
  if (i < 0 || i >= kMeterCount) return 0.0f;
  return meters_[static_cast<std::size_t>(i)].load(std::memory_order_relaxed);
}

std::string Re78Effect::parameterText(int i) const {
  const float v = param(i);
  switch (i) {
    case kInputA:
    case kOutputA:
    case kInputB:
    case kOutputB:
      if (v <= 0.0f) return "Off";
      return fx::formatDb(static_cast<float>(-re78::potAttenuationDb(v)));
    case kAttack:
      if (re78::attackOff(v)) return "OFF";
      return fx::formatNumber(static_cast<float>(re78::attackScale(v)), 1);
    case kRelease: return fx::formatNumber(static_cast<float>(re78::releaseScale(v)), 1);
    case kRatio: return std::to_string(re78::kRatioValue[static_cast<std::size_t>(ratioIndex())]) + ":1";
    case kStereo: return v > 0.5f ? "Stereo" : "A/B";
    case kMeter: {
      static constexpr const char* kNames[kMeterSelCount] = {"GR", "+8", "+4"};
      return kNames[meterSelection()];
    }
    case kPeak: return v > 0.5f ? "Peak" : "Avg";
    case kPower: return v > 0.5f ? "On" : "Off";
    case kAll: return v > 0.5f ? "All" : "Off";
    case kMix: return fx::formatPercent(v);
    default: return AudioProcessor::parameterText(i);
  }
}

float Re78Effect::parameterValueAt(int i, float n) const {
  switch (i) {
    case kInputA:
    case kOutputA:
    case kInputB:
    case kOutputB: return n <= 0.0f ? -144.0f : static_cast<float>(-re78::potAttenuationDb(n));
    case kAttack: return static_cast<float>(re78::attackScale(n));
    case kRelease: return static_cast<float>(re78::releaseScale(n));
    case kRatio: return static_cast<float>(re78::kRatioValue[static_cast<std::size_t>(stepIndex(n, re78::kRatioCount))]);
    case kMix: return n * 100.0f;
    default: return AudioProcessor::parameterValueAt(i, n);
  }
}

}
