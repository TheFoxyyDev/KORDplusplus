#include "analogpack/devices/varimucore/VariMuEffect.h"

#include "analogpack/core/Denormals.h"
#include "analogpack/host/EffectUtil.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>
#include <vector>

namespace analogpack {
namespace {
std::vector<ParameterInfo> parametersFor(varimu::Model model) {
  const bool limiter = model == varimu::kModelLimiter;
  return {
      {"input", "Input", "dB", 0.7f, VariMuEffect::kInputSteps},
      {"vernier", "Fine", "dB", 1.0f, 0},
      {"output", "Output", "dB", 0.7f, 0},
      limiter ? ParameterInfo{"gain", "Gain", "", 0.0f, 2}
              : ParameterInfo{"ratio", "Ratio", "", fx::stepValue(varimu::kRatio4, varimu::kRatioCount),
                              varimu::kRatioCount},
      {"attack", "Attack", "", VariMuEffect::normalizedForAttackScale(4.0f), 0},
      {"release", "Release", "", 0.5f, 0},
      {"meter", "Meter", "", fx::stepValue(VariMuEffect::kMeterGr, VariMuEffect::kMeterCount),
       VariMuEffect::kMeterCount},
      {"power", "Mode", "", 1.0f, 2},
      {"link", "Stereo link", "", 1.0f, 2},
      {"mix", "Mix", "%", 1.0f, 0},
      {"platebal", "Plate balance", "%", 0.5f, 0},
      {"cathodebal", "Cathode balance", "%", 0.5f, 0},
  };
}

double vernierDb(float n) {
  const varimu::Parts p = varimu::Parts::standard(varimu::kModelCompressor);
  const double r1 = p.r1 * (1.0 - std::clamp(static_cast<double>(n), 0.0, 1.0));
  return 20.0 * std::log10(2.0 * p.rSource / (2.0 * p.rSource + r1));
}

}

double VariMuEffect::inputAttDb(float n) {
  return 40.0 - 2.0 * fx::stepIndex(n, kInputSteps);
}

float VariMuEffect::attackKnob(float n) {
  return std::clamp((n - kAttackOffZone) / (1.0f - kAttackOffZone), 0.0f, 1.0f);
}

float VariMuEffect::normalizedForAttackScale(float scale) {
  const float k = std::clamp((scale - 1.0f) / 6.0f, 0.0f, 1.0f);
  return kAttackOffZone + k * (1.0f - kAttackOffZone);
}

int VariMuEffect::meterOf(float n) { return fx::stepIndex(n, kMeterCount); }

VariMuEffect::VariMuEffect(PluginDescription desc, varimu::Model model)
    : EffectBase(std::move(desc), parametersFor(model)), model_(model) {}

varimu::Controls VariMuEffect::controls() const {
  varimu::Controls c;
  c.inputAttDb = inputAttDb(param(kInput));
  c.vernier = 1.0 - std::clamp(static_cast<double>(param(kVernier)), 0.0, 1.0);
  c.outputAttDb = outputAttDb(param(kOutput));
  if (model_ == varimu::kModelLimiter) {
    c.gainHigh = param(kSelector) >= 0.5f;
    c.ratio = varimu::kRatio12;
  } else {
    c.gainHigh = false;
    c.ratio = fx::stepIndex(param(kSelector), varimu::kRatioCount);
  }
  c.limiting = !attackOff(param(kAttack));
  c.attack = attackKnob(param(kAttack));
  c.release = param(kRelease);
  c.plateBalance = param(kPlateBal);
  c.cathodeBalance = param(kCathodeBal);
  return c;
}

void VariMuEffect::prepare(const ProcessSetup& setup) {
  storeSetup(setup);
  factor_ = sampleRate_ <= 50000.0 ? 4 : (sampleRate_ <= 100000.0 ? 2 : 1);
  const varimu::Parts parts = varimu::Parts::standard(model_);
  for (varimu::Channel& c : ch_) {
    c.prepare(sampleRate_ * factor_, parts);
    c.setControls(controls());
    c.reset();
  }
  vu_.prepare(sampleRate_);
  fadeStep_ = static_cast<float>(1.0 / std::max(1.0, kPowerFadeSeconds * sampleRate_));
  wasOn_ = param(kPower) >= 0.5f;
  fade_ = wasOn_ ? 1.0f : 0.0f;
  for (Os& o : os_) o.dry.setDelay(latencyFrames());
  reset();
}

void VariMuEffect::reset() {
  resetChain();
  for (Os& o : os_) o.dry.reset();
}

void VariMuEffect::resetChain() {
  for (varimu::Channel& c : ch_) {
    c.setControls(controls());
    c.reset();
  }
  for (Os& o : os_) {
    o.first.reset();
    o.second.reset();
  }
  vu_.reset();
  gr_.store(0.0f, std::memory_order_relaxed);
}

void VariMuEffect::processChannels(float* left, float* right, int frames, bool link, float mix, bool meterInput,
                                   float powerTarget) {
  constexpr double kIn = varimu::kVoltsPerUnit, kOut = 1.0 / varimu::kVoltsPerUnit;
  float* chans[2] = {left, right};
  const int count = right ? 2 : 1;
  for (int k = 0; k < frames; ++k) {
    const float in[2] = {os_[0].dry.process(chans[0][k]), count == 2 ? os_[1].dry.process(chans[1][k]) : 0.0f};

    double sub[2][4] = {};
    for (int c = 0; c < count; ++c) {
      const float x = chans[c][k];
      if (factor_ == 1) {
        sub[c][0] = x;
      } else if (factor_ == 2) {
        float a = 0.0f, b = 0.0f;
        os_[static_cast<std::size_t>(c)].first.up(x, a, b);
        sub[c][0] = a;
        sub[c][1] = b;
      } else {
        float a = 0.0f, b = 0.0f, a0 = 0.0f, a1 = 0.0f, b0 = 0.0f, b1 = 0.0f;
        Os& o = os_[static_cast<std::size_t>(c)];
        o.first.up(x, a, b);
        o.second.up(a, a0, a1);
        o.second.up(b, b0, b1);
        sub[c][0] = a0;
        sub[c][1] = a1;
        sub[c][2] = b0;
        sub[c][3] = b1;
      }
    }
    for (int i = 0; i < factor_; ++i) {
      double loudIn = 0.0, loudOut = 0.0;
      for (int c = 0; c < count; ++c) {
        const double v = sub[c][i] * kIn;
        loudIn = std::max(loudIn, std::fabs(v));
        const double y = ch_[static_cast<std::size_t>(c)].process(v);
        sub[c][i] = y * kOut;
        loudOut = std::max(loudOut, std::fabs(y));
      }

      if (count == 2 && link) varimu::Channel::controlLinked(ch_[0], ch_[1]);
      else
        for (int c = 0; c < count; ++c) ch_[static_cast<std::size_t>(c)].control();
      vu_.feed(meterInput ? loudIn : loudOut);
    }

    for (int c = 0; c < count; ++c) {
      Os& o = os_[static_cast<std::size_t>(c)];
      float y = 0.0f;
      if (factor_ == 1) {
        y = static_cast<float>(sub[c][0]);
      } else if (factor_ == 2) {
        y = o.first.down(static_cast<float>(sub[c][0]), static_cast<float>(sub[c][1]));
      } else {
        const float a = o.second.down(static_cast<float>(sub[c][0]), static_cast<float>(sub[c][1]));
        const float b = o.second.down(static_cast<float>(sub[c][2]), static_cast<float>(sub[c][3]));
        y = o.first.down(a, b);
      }
      chans[c][k] = y;
    }

    if (fade_ != powerTarget)
      fade_ = powerTarget > fade_ ? std::min(powerTarget, fade_ + fadeStep_) : std::max(powerTarget, fade_ - fadeStep_);
    const float share = mix * fade_;
    if (share < 1.0f)
      for (int c = 0; c < count; ++c) chans[c][k] = in[c] * (1.0f - share) + chans[c][k] * share;
  }
}

void VariMuEffect::process(ProcessContext& ctx) {
  ScopedNoDenormals noDenormals;
  AudioBuffer& a = ctx.audio;
  if (a.frames <= 0) return;

  const bool on = param(kPower) >= 0.5f;
  if (!on && fade_ <= 0.0f) {
    for (int ch = 0; ch < std::min(a.numChannels, 2); ++ch) {
      float* s = a.channel(ch);
      for (int f = 0; f < a.frames; ++f) s[f] = os_[static_cast<std::size_t>(ch)].dry.process(s[f]);
    }
    wasOn_ = false;
    gr_.store(0.0f, std::memory_order_relaxed);
    vu_.advance(fetcore::VuMeter::kOff, 0.0, a.frames);
    return;
  }
  if (on && !wasOn_) {
    resetChain();
    wasOn_ = true;
  }

  const varimu::Controls c = controls();
  for (varimu::Channel& ch : ch_) ch.setControls(c);

  const int meter = meterOf(param(kMeter));
  float* left = a.channel(0);
  float* right = a.numChannels > 1 ? a.channel(1) : nullptr;
  processChannels(left, right, a.frames, param(kLink) >= 0.5f, std::clamp(param(kMix), 0.0f, 1.0f),
                  meter == kMeterInput, on ? 1.0f : 0.0f);

  double gr = ch_[0].meterReductionDb();
  if (right) gr = std::max(gr, ch_[1].meterReductionDb());
  gr_.store(static_cast<float>(gr), std::memory_order_relaxed);

  vu_.advance(meter == kMeterGr ? fetcore::VuMeter::kGainReduction : fetcore::VuMeter::kPlus8, gr, a.frames);
}

MeterInfo VariMuEffect::meterInfo(int i) const {
  if (i == 0) return {"gr", "GR", "dB", 0.0f, 20.0f, true};
  if (i == 1) return {"vu", "VU", "", 0.0f, 1.6f, false};
  return {};
}

float VariMuEffect::meterValue(int i) const {
  if (i == 0) return reductionDb();
  if (i == 1) return needle();
  return 0.0f;
}

float VariMuEffect::parameterValueAt(int i, float n) const {
  switch (i) {
    case kInput: return static_cast<float>(-inputAttDb(n));
    case kVernier: return static_cast<float>(vernierDb(n));
    case kOutput: return static_cast<float>(-outputAttDb(n));
    case kSelector: {
      if (model_ == varimu::kModelLimiter) return n >= 0.5f ? 1.0f : 0.0f;
      static constexpr float table[varimu::kRatioCount] = {2.0f, 4.0f, 8.0f, 12.0f};
      return table[fx::stepIndex(n, varimu::kRatioCount)];
    }
    case kAttack: return attackOff(n) ? 0.0f : attackScale(n);
    case kRelease: return releaseScale(n);
    case kMeter: return static_cast<float>(meterOf(n));
    case kPower:
    case kLink: return n >= 0.5f ? 1.0f : 0.0f;
    case kMix: return n * 100.0f;
    case kPlateBal:
    case kCathodeBal: return (n - 0.5f) * 200.0f;
    default: return AudioProcessor::parameterValueAt(i, n);
  }
}

std::string VariMuEffect::parameterText(int i) const {
  const float n = param(i);
  char buf[32];
  switch (i) {
    case kInput: return fx::formatDb(static_cast<float>(-inputAttDb(n)));
    case kVernier: return fx::formatDb(static_cast<float>(vernierDb(n)));
    case kOutput: return fx::formatDb(static_cast<float>(-outputAttDb(n)));
    case kSelector: {
      if (model_ == varimu::kModelLimiter) return n >= 0.5f ? "HI" : "LO";
      static constexpr int table[varimu::kRatioCount] = {2, 4, 8, 12};
      std::snprintf(buf, sizeof buf, "%d : 1", table[fx::stepIndex(n, varimu::kRatioCount)]);
      return buf;
    }
    case kAttack:
      if (attackOff(n)) return "Off";
      std::snprintf(buf, sizeof buf, "%.1f", static_cast<double>(attackScale(n)));
      return buf;
    case kRelease:
      std::snprintf(buf, sizeof buf, "%.1f", static_cast<double>(releaseScale(n)));
      return buf;
    case kMeter:
      switch (meterOf(n)) {
        case kMeterInput: return "Input";
        case kMeterOutput: return "Output";
        default: return "GR";
      }
    case kPower: return n >= 0.5f ? "On" : "Off";
    case kLink: return n >= 0.5f ? "Linked" : "Separate";
    case kMix:
      std::snprintf(buf, sizeof buf, "%.0f %%", static_cast<double>(n) * 100.0);
      return buf;
    case kPlateBal:
    case kCathodeBal:
      std::snprintf(buf, sizeof buf, "%+.0f %%", static_cast<double>(n - 0.5f) * 200.0);
      return buf;
    default: return {};
  }
}

}
