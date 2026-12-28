#include "analogpack/devices/re76/Re76Effect.h"

#include "analogpack/core/Denormals.h"
#include "analogpack/host/EffectUtil.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace analogpack {
namespace {
constexpr int kMeterSteps = fetcore::VuMeter::kModeCount;

}

float Re76Effect::attackKnob(float n) {
  return std::clamp((n - kAttackOffZone) / (1.0f - kAttackOffZone), 0.0f, 1.0f);
}

float Re76Effect::normalizedForAttackScale(float scale) {
  const float k = std::clamp((scale - 1.0f) / 6.0f, 0.0f, 1.0f);
  return kAttackOffZone + k * (1.0f - kAttackOffZone);
}

int Re76Effect::ratioOf(float n) {
  const int step = fx::stepIndex(n, kRatioSteps);
  return step == 0 ? re76::kRatioNone : step - 1;
}

float Re76Effect::ratioNormalized(int ratio) {
  const int step = ratio == re76::kRatioNone ? 0 : std::clamp(ratio, 0, static_cast<int>(re76::kRatioAll)) + 1;
  return static_cast<float>(step) / static_cast<float>(kRatioSteps - 1);
}
int Re76Effect::meterOf(float n) { return fx::stepIndex(n, kMeterSteps); }

Re76Effect::Re76Effect(PluginDescription desc)
    : EffectBase(std::move(desc),
                 {
                     {"input", "Input", "dB", 0.5f, 0},
                     {"output", "Output", "dB", 0.5f, 0},
                     {"attack", "Attack", "", normalizedForAttackScale(3.0f), 0},
                     {"release", "Release", "", 0.75f, 0},
                     {"ratio", "Ratio", "", ratioNormalized(re76::kRatio4), kRatioSteps},
                     {"meter", "Meter", "", 0.0f, kMeterSteps},
                     {"link", "Stereo link", "", 1.0f, 2},
                     {"mix", "Mix", "%", 1.0f, 0},
                 }) {}

void Re76Effect::prepare(const ProcessSetup& setup) {
  storeSetup(setup);
  factor_ = sampleRate_ <= 50000.0 ? 4 : (sampleRate_ <= 100000.0 ? 2 : 1);
  for (re76::Channel& c : ch_) c.prepare(sampleRate_ * factor_);
  vu_.prepare(sampleRate_);
  for (Os& o : os_) o.dry.setDelay(latencyFrames());
  reset();
}

void Re76Effect::reset() {
  resetChain();
  for (Os& o : os_) o.dry.reset();
}

void Re76Effect::resetChain() {
  for (re76::Channel& c : ch_) c.reset();
  for (Os& o : os_) {
    o.first.reset();
    o.second.reset();
  }
  vu_.reset();
  gr_.store(0.0f, std::memory_order_relaxed);
}

void Re76Effect::processChannels(float* left, float* right, int frames, bool link, float mix) {
  constexpr double kIn = re76::kVoltsPerUnit, kOut = 1.0 / re76::kVoltsPerUnit;
  float* chans[2] = {left, right};
  const int count = right ? 2 : 1;
  for (int k = 0; k < frames; ++k) {
    double sub[2][4] = {};
    for (int c = 0; c < count; ++c) {
      const float x = chans[c][k];
      if (factor_ == 1) {
        sub[c][0] = x;
      } else if (factor_ == 2) {
        float a = 0.0f, b = 0.0f;
        os_[c].first.up(x, a, b);
        sub[c][0] = a;
        sub[c][1] = b;
      } else {
        float a = 0.0f, b = 0.0f, a0 = 0.0f, a1 = 0.0f, b0 = 0.0f, b1 = 0.0f;
        os_[c].first.up(x, a, b);
        os_[c].second.up(a, a0, a1);
        os_[c].second.up(b, b0, b1);
        sub[c][0] = a0;
        sub[c][1] = a1;
        sub[c][2] = b0;
        sub[c][3] = b1;
      }
    }
    for (int i = 0; i < factor_; ++i) {
      if (count == 2 && link) {
        double va = sub[0][i] * kIn, vb = sub[1][i] * kIn;
        re76::Channel::processLinked(ch_[0], ch_[1], va, vb);
        sub[0][i] = va * kOut;
        sub[1][i] = vb * kOut;
        vu_.feed(std::max(std::fabs(va), std::fabs(vb)));
      } else {
        double loud = 0.0;
        for (int c = 0; c < count; ++c) {
          const double v = ch_[static_cast<std::size_t>(c)].process(sub[c][i] * kIn);
          sub[c][i] = v * kOut;
          loud = std::max(loud, std::fabs(v));
        }
        vu_.feed(loud);
      }
    }

    for (int c = 0; c < count; ++c) {
      float y = 0.0f;
      if (factor_ == 1) {
        y = static_cast<float>(sub[c][0]);
      } else if (factor_ == 2) {
        y = os_[c].first.down(static_cast<float>(sub[c][0]), static_cast<float>(sub[c][1]));
      } else {
        const float a = os_[c].second.down(static_cast<float>(sub[c][0]), static_cast<float>(sub[c][1]));
        const float b = os_[c].second.down(static_cast<float>(sub[c][2]), static_cast<float>(sub[c][3]));
        y = os_[c].first.down(a, b);
      }
      const float dry = os_[c].dry.process(chans[c][k]);
      chans[c][k] = mix < 1.0f ? dry * (1.0f - mix) + y * mix : y;
    }
  }
}

void Re76Effect::process(ProcessContext& ctx) {
  ScopedNoDenormals noDenormals;
  AudioBuffer& a = ctx.audio;
  if (a.frames <= 0) return;

  const int meter = meterOf(param(kMeter));
  const bool on = meter != fetcore::VuMeter::kOff;
  if (!on) {
    for (int c = 0; c < std::min(a.numChannels, 2); ++c) {
      float* s = a.channel(c);
      for (int f = 0; f < a.frames; ++f) s[f] = os_[static_cast<std::size_t>(c)].dry.process(s[f]);
    }
    wasOn_ = false;
    gr_.store(0.0f, std::memory_order_relaxed);
    vu_.advance(fetcore::VuMeter::kOff, 0.0, a.frames);
    return;
  }
  if (!wasOn_) {
    resetChain();
    wasOn_ = true;
  }

  re76::Controls c;
  c.input = param(kInput);
  c.output = param(kOutput);
  c.limiting = !attackOff(param(kAttack));
  c.attack = attackKnob(param(kAttack));
  c.release = param(kRelease);
  c.ratio = ratioOf(param(kRatio));
  for (re76::Channel& ch : ch_) ch.setControls(c);

  float* left = a.channel(0);
  float* right = a.numChannels > 1 ? a.channel(1) : nullptr;
  processChannels(left, right, a.frames, param(kLink) >= 0.5f, std::clamp(param(kMix), 0.0f, 1.0f));

  double gr = ch_[0].meterReductionDb();
  if (right) gr = std::max(gr, ch_[1].meterReductionDb());
  gr_.store(static_cast<float>(gr), std::memory_order_relaxed);
  vu_.advance(meter, gr, a.frames);
}

MeterInfo Re76Effect::meterInfo(int i) const {
  if (i == 0) return {"gr", "GR", "dB", 0.0f, 20.0f, true};
  if (i == 1) return {"vu", "VU", "", 0.0f, 1.6f, false};
  return {};
}

float Re76Effect::meterValue(int i) const {
  if (i == 0) return reductionDb();
  if (i == 1) return needle();
  return 0.0f;
}

float Re76Effect::parameterValueAt(int i, float n) const {
  switch (i) {
    case kInput:
    case kOutput: return static_cast<float>(std::max(-96.0, re76::potDb(n)));
    case kAttack: return attackOff(n) ? 0.0f : attackScale(n);
    case kRelease: return releaseScale(n);
    case kRatio: {
      static constexpr float table[kRatioSteps] = {1.0f, 4.0f, 8.0f, 12.0f, 20.0f, 30.0f};
      return table[fx::stepIndex(n, kRatioSteps)];
    }
    case kMeter: return static_cast<float>(meterOf(n));
    case kLink: return n >= 0.5f ? 1.0f : 0.0f;
    case kMix: return n * 100.0f;
    default: return AudioProcessor::parameterValueAt(i, n);
  }
}

std::string Re76Effect::parameterText(int i) const {
  const float n = param(i);
  char buf[32];
  switch (i) {
    case kInput:
    case kOutput: {
      const double db = re76::potDb(n);
      if (db <= -199.0) return "-∞ dB";
      return fx::formatDb(static_cast<float>(db));
    }
    case kAttack:
      if (attackOff(n)) return "Off";
      std::snprintf(buf, sizeof buf, "%.1f", static_cast<double>(attackScale(n)));
      return buf;
    case kRelease:
      std::snprintf(buf, sizeof buf, "%.1f", static_cast<double>(releaseScale(n)));
      return buf;
    case kRatio: {
      const int r = ratioOf(n);
      if (r == re76::kRatioAll) return "All";
      if (r == re76::kRatioNone) return "None";
      static constexpr int table[4] = {4, 8, 12, 20};
      std::snprintf(buf, sizeof buf, "%d : 1", table[r]);
      return buf;
    }
    case kMeter: {
      switch (meterOf(n)) {
        case fetcore::VuMeter::kGainReduction: return "GR";
        case fetcore::VuMeter::kPlus8: return "+8";
        case fetcore::VuMeter::kPlus4: return "+4";
        default: return "Off";
      }
    }
    case kLink: return n >= 0.5f ? "Linked" : "Separate";
    case kMix:
      std::snprintf(buf, sizeof buf, "%.0f %%", static_cast<double>(n) * 100.0);
      return buf;
    default: return {};
  }
}

}
