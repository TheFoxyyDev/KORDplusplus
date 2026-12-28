#include "analogpack/devices/compgate3630/Comp3630Effect.h"

#include "analogpack/core/Denormals.h"
#include "analogpack/host/EffectUtil.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace analogpack {
namespace {
constexpr double kZeroVuPeak = 1.2277 * 1.41421356;

constexpr double kDbuToDbfs = -18.0;

std::string formatRatio(double r) {
  if (r > 100.0) return "∞:1";
  char buf[32];
  std::snprintf(buf, sizeof buf, r >= 10.0 ? "%.0f:1" : "%.1f:1", r);
  return buf;
}

}

Comp3630Effect::Comp3630Effect(PluginDescription desc)
    : EffectBase(std::move(desc),
                 {
                     {"threshold", "Threshold", "dB", 0.55f, 0},
                     {"ratio", "Ratio", "", 0.5f, 0},
                     {"attack", "Attack", "ms", 0.35f, 0},
                     {"release", "Release", "ms", 0.45f, 0},
                     {"gain", "Gain", "dB", 0.5f, 0},
                     {"gatethreshold", "Gate threshold", "dB", 0.0f, 0},
                     {"gaterate", "Gate rate", "ms", 0.3f, 0},
                     {"peak", "Peak/RMS", "", 0.0f, 2},
                     {"softknee", "Knee", "", 0.0f, 2},
                     {"bypass", "Bypass", "", 0.0f, 2},
                     {"link", "Stereo link", "", 1.0f, 2},
                     {"level", "Level", "", 1.0f, 2},
                     {"monitor", "Meter", "", 1.0f, 2},
                     {"mix", "Mix", "%", 1.0f, 0},
                 }) {
  clearMeters();
}

c3630::Knobs Comp3630Effect::knobs() const {
  c3630::Knobs k;
  k.threshold = param(kThreshold);
  k.ratio = param(kRatio);
  k.attack = param(kAttack);
  k.release = param(kRelease);
  k.gain = param(kGain);
  k.gateThreshold = param(kGateThreshold);
  k.gateRate = param(kGateRate);
  k.peak = param(kPeak) > 0.5f;
  k.softKnee = param(kSoftKnee) > 0.5f;
  k.bypass = param(kBypass) > 0.5f;
  return k;
}

void Comp3630Effect::prepare(const ProcessSetup& setup) {
  storeSetup(setup);
  mix_.prepare(sampleRate_, 20.0f);
  for (Channel& c : ch_) c.dry.setDelay(dyn::kLinearLatency2x);
  reset();
}

void Comp3630Effect::reset() {
  for (Channel& c : ch_) {
    c.rms.reset();
    c.gate.reset();
    c.control.reset();
    c.audio.reset();
    c.os.reset();
    c.upSc.reset();
    c.dry.reset();
    c.inPeak = c.outPeak = 0.0;
  }
  linked_.reset();
  fresh_ = true;
  clearMeters();
}

void Comp3630Effect::clearMeters() {
  for (std::size_t i = 0; i < meters_.size(); ++i)
    meters_[i].store(i >= kInA && i <= kOutB ? -90.0f : 0.0f, std::memory_order_relaxed);
}

int Comp3630Effect::tailFrames() const {
  return static_cast<int>(0.05 * sampleRate_);
}

void Comp3630Effect::process(ProcessContext& ctx) {
  ScopedNoDenormals noDenormals;
  AudioBuffer& a = ctx.audio;
  if (a.frames <= 0 || a.numChannels <= 0) return;

  const c3630::Derived d = c3630::derive(knobs(), 2.0 * sampleRate_);
  const int n = std::min(a.numChannels, 2);
  const bool link = n == 2 && param(kLink) > 0.5f;
  const bool minusTen = param(kLevel) < 0.5f;
  const double gIn = (minusTen ? kMinusTenGain : 1.0) * kVoltsFullScale;
  const double gOut = (minusTen ? 1.0 / kMinusTenGain : 1.0) / kVoltsFullScale;
  const AudioBuffer* sc = ctx.sidechain;
  const bool external = sc && sc->numChannels > 0 && sc->frames >= a.frames;
  sidechainActive_.store(external, std::memory_order_relaxed);
  channels_.store(n, std::memory_order_relaxed);

  for (Channel& c : ch_) c.inPeak = c.outPeak = 0.0;
  mix_.setTarget(param(kMix));
  if (fresh_) {
    mix_.reset(mix_.target());
    fresh_ = false;
  }

  if (mix_.target() <= 0.0f && mix_.settled(1e-6f)) mix_.reset(0.0f);
  if (mix_.target() >= 1.0f && mix_.settled(1e-4f)) mix_.reset(1.0f);

  for (int k = 0; k < a.frames; ++k) {
    float dry = 0.0f, wet = 1.0f;
    fx::dryWet(mix_.next(), dry, wet);
    float xs[2][2] = {}, ss[2][2] = {};
    for (int c = 0; c < n; ++c) {
      Channel& chn = ch_[static_cast<std::size_t>(c)];
      chn.os.up(a.channel(c)[k], xs[c][0], xs[c][1]);
      if (external) {
        const float s = sc->channel(std::min(c, sc->numChannels - 1))[k];
        chn.upSc.up(s, ss[c][0], ss[c][1]);
      }
    }
    float ys[2][2] = {};
    for (int o = 0; o < 2; ++o) {
      double vin[2] = {}, vsc[2] = {}, ec[2] = {};
      for (int c = 0; c < n; ++c) {
        vin[c] = c3630::rail(static_cast<double>(xs[c][o]) * gIn);

        vsc[c] = external ? static_cast<double>(ss[c][o]) * kVoltsFullScale : vin[c];
      }
      if (link) {
        linked_.step(0.5 * (vsc[0] * vsc[0] + vsc[1] * vsc[1]), d.rmsAlpha);
        const double g0 = ch_[0].gate.step(vsc[0], d);
        const double g1 = ch_[1].gate.step(vsc[1], d);
        ec[0] = ec[1] = ch_[0].control.step(linked_.volts(), std::max(g0, g1), d);
      } else {
        for (int c = 0; c < n; ++c) {
          Channel& chn = ch_[static_cast<std::size_t>(c)];
          chn.rms.step(vsc[c] * vsc[c], d.rmsAlpha);
          ec[c] = chn.control.step(chn.rms.volts(), chn.gate.step(vsc[c], d), d);
        }
      }
      for (int c = 0; c < n; ++c) {
        Channel& chn = ch_[static_cast<std::size_t>(c)];
        const double vout = chn.audio.step(vin[c], ec[c], d);
        chn.inPeak = std::max(chn.inPeak, std::fabs(vin[c]));
        chn.outPeak = std::max(chn.outPeak, std::fabs(vout));
        ys[c][o] = static_cast<float>(vout * gOut);
      }
    }

    for (int c = 0; c < n; ++c) {
      Channel& chn = ch_[static_cast<std::size_t>(c)];
      const float y = chn.os.down(ys[c][0], ys[c][1]);
      a.channel(c)[k] = chn.dry.process(a.channel(c)[k]) * dry + y * wet;
    }
  }

  for (int c = 0; c < 2; ++c) {
    const Channel& src = ch_[static_cast<std::size_t>(link ? 0 : std::min(c, n - 1))];
    const Channel& lvl = ch_[static_cast<std::size_t>(std::min(c, n - 1))];
    const auto i = static_cast<std::size_t>(c);
    meters_[kGrA + i].store(static_cast<float>(src.control.reductionDb()), std::memory_order_relaxed);
    meters_[kGateA + i].store(static_cast<float>(src.control.gateClosed()), std::memory_order_relaxed);
    const auto db = [](double v) { return static_cast<float>(20.0 * std::log10(v / kZeroVuPeak + 1e-9)); };
    const float inDb = db(lvl.inPeak), outDb = db(lvl.outPeak);

    meters_[kInA + i].store(std::max(inDb, meters_[kInA + i].load(std::memory_order_relaxed)),
                            std::memory_order_relaxed);
    meters_[kOutA + i].store(std::max(outDb, meters_[kOutA + i].load(std::memory_order_relaxed)),
                             std::memory_order_relaxed);
  }
}

MeterInfo Comp3630Effect::meterInfo(int i) const {
  switch (i) {
    case kGrA: return {"gr_a", "Reduction A", "dB", -30.0f, 0.0f, true};
    case kGrB: return {"gr_b", "Reduction B", "dB", -30.0f, 0.0f, true};
    case kInA: return {"in_a", "Input A", "dB", -30.0f, 6.0f, false};
    case kInB: return {"in_b", "Input B", "dB", -30.0f, 6.0f, false};
    case kOutA: return {"out_a", "Output A", "dB", -30.0f, 6.0f, false};
    case kOutB: return {"out_b", "Output B", "dB", -30.0f, 6.0f, false};
    case kGateA: return {"gate_a", "Gate A closed", "", 0.0f, 1.0f, false};
    case kGateB: return {"gate_b", "Gate B closed", "", 0.0f, 1.0f, false};
    default: return {};
  }
}

float Comp3630Effect::meterValue(int i) const {
  if (i < 0 || i >= kMeterCount) return 0.0f;
  auto& m = meters_[static_cast<std::size_t>(i)];
  if (i >= kInA && i <= kOutB) return m.exchange(-90.0f, std::memory_order_relaxed);
  return m.load(std::memory_order_relaxed);
}

std::string Comp3630Effect::parameterText(int i) const {
  const float n = param(i);
  const double levelShift = param(kLevel) < 0.5f ? -20.0 * std::log10(kMinusTenGain) : 0.0;
  switch (i) {
    case kThreshold:
      return fx::formatDb(static_cast<float>(c3630::thresholdDbu(n) + kDbuToDbfs + levelShift));
    case kRatio: return formatRatio(c3630::ratioAt(n));
    case kAttack: return fx::formatMs(static_cast<float>(c3630::attackSeconds(n) * 1000.0));
    case kRelease: return fx::formatMs(static_cast<float>(c3630::releaseSeconds(n) * 1000.0));
    case kGain: return fx::formatDb(static_cast<float>(c3630::gainDb(n)));
    case kGateThreshold: {
      const double v = c3630::gateThresholdVolts(n);
      if (v <= 1e-4) return "Off";
      return fx::formatDb(static_cast<float>(20.0 * std::log10(v / kVoltsFullScale) + levelShift));
    }
    case kGateRate: return fx::formatMs(static_cast<float>(c3630::gateRateSeconds(n) * 1000.0));
    case kPeak: return n > 0.5f ? "Peak" : "RMS";
    case kSoftKnee: return n > 0.5f ? "Soft" : "Hard";
    case kBypass: return n > 0.5f ? "Bypass" : "Effect";
    case kLink: return n > 0.5f ? "Stereo" : "Dual";
    case kLevel: return n > 0.5f ? "+4 dBu" : "-10 dBV";
    case kMonitorOutput: return n > 0.5f ? "Output" : "Input";
    case kMix: return fx::formatPercent(n);
    default: return AudioProcessor::parameterText(i);
  }
}

}
