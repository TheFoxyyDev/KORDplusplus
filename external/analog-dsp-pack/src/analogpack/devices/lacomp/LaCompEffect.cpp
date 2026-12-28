#include "analogpack/devices/lacomp/LaCompEffect.h"

#include "analogpack/core/Denormals.h"
#include "analogpack/host/EffectUtil.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <utility>

namespace analogpack {
namespace {
constexpr float kPotSmoothMs = 30.0f;
constexpr float kPowerFadeMs = 20.0f;
constexpr float kMinGainDb = -60.0f;

}

LaCompEffect::LaCompEffect(PluginDescription desc)
    : EffectBase(std::move(desc), {
                                      {"peakReduction", "Peak Reduction", "", 0.4f, 0},
                                      {"gain", "Gain", "", 0.5f, 0},
                                      {"limit", "Compress/Limit", "", 0.0f, 2},
                                      {"meter", "Meter", "", fx::stepValue(kMeterReduction, kMeterModes),
                                       kMeterModes},
                                      {"power", "On/off", "", 1.0f, 2},
                                      {"emphasis", "Sidechain highs", "dB", 0.0f, 0},
                                      {"link", "Stereo link", "", 1.0f, 2},
                                      {"mix", "Mix", "%", 1.0f, 0},
                                  }) {}

double LaCompEffect::gainOf(float n) { return lacomp::audioTaper(n) / lacomp::audioTaper(0.5); }

float LaCompEffect::gainDb(float n) {
  return std::max(kMinGainDb, static_cast<float>(20.0 * std::log10(std::max(gainOf(n), 1e-6))));
}

float LaCompEffect::emphasisDb(float n) {
  const double r = r37Of(std::clamp(n, 0.0f, 1.0f));
  return static_cast<float>(20.0 * std::log10(lacomp::SidechainFilter::magnitude(r, 15000.0) /
                                               lacomp::SidechainFilter::magnitude(r, 500.0)));
}

int LaCompEffect::meterModeOf(float n) { return fx::stepIndex(n, kMeterModes); }

void LaCompEffect::prepare(const ProcessSetup& setup) {
  storeSetup(setup);
  leveler_.prepare(sampleRate_);
  for (Channel& c : ch_) c.stage.prepare(4.0 * sampleRate_);
  peak_.prepare(sampleRate_, kPotSmoothMs);
  gain_.prepare(sampleRate_, kPotSmoothMs);
  r37_.prepare(sampleRate_, kPotSmoothMs);
  mix_.prepare(sampleRate_, kPotSmoothMs);
  power_.prepare(sampleRate_, kPowerFadeMs);
  for (Channel& c : ch_) c.dry.setDelay(dyn::kLinearLatency4x);
  reset();
}

void LaCompEffect::reset() {
  leveler_.reset();
  for (Channel& c : ch_) {
    c.os1.reset();
    c.os2.reset();
    c.dry.reset();
    c.stage.reset();
  }
  fresh_ = true;
  reduction_.store(0.0f, std::memory_order_relaxed);
  output_.store(-100.0f, std::memory_order_relaxed);
}

void LaCompEffect::process(ProcessContext& ctx) {
  ScopedNoDenormals noDenormals;
  AudioBuffer& a = ctx.audio;
  const int frames = a.frames;
  const int channels = std::min(a.numChannels, 2);
  if (frames <= 0 || channels <= 0) return;

  const bool limit = param(kLimit) > 0.5f;
  const bool linked = param(kLink) > 0.5f;
  peak_.setTarget(param(kPeakReduction));
  gain_.setTarget(static_cast<float>(gainOf(param(kGain))));
  r37_.setTarget(param(kEmphasis));
  power_.setTarget(param(kPower) > 0.5f ? 1.0f : 0.0f);
  mix_.setTarget(param(kMix));
  if (fresh_) {
    for (Smoother* s : {&peak_, &gain_, &r37_, &power_, &mix_}) s->reset(s->target());
    fresh_ = false;
  }

  for (Smoother* s : {&mix_, &power_}) {
    if (s->target() <= 0.0f && s->settled(1e-6f)) s->reset(0.0f);
    if (s->target() >= 1.0f && s->settled(1e-4f)) s->reset(1.0f);
  }

  const double vpu = lacomp::voltsPerUnit();
  double absSum = 0.0;
  for (int start = 0; start < frames; start += kControlStep) {
    const int n = std::min(kControlStep, frames - start);
    leveler_.setControls(peak_.advance(n), limit, r37Of(r37_.advance(n)), linked);
    for (int f = start; f < start + n; ++f) {
      const double gain = gain_.next();
      const double wet = power_.next();
      const double mix = mix_.next();
      std::array<double, 2> dry{}, volts{};
      for (int c = 0; c < channels; ++c) {
        dry[static_cast<std::size_t>(c)] = a.channel(c)[f];
        volts[static_cast<std::size_t>(c)] = dry[static_cast<std::size_t>(c)] * vpu;
      }
      leveler_.process(volts.data(), channels);
      for (int c = 0; c < channels; ++c) {
        const auto i = static_cast<std::size_t>(c);
        Channel& st = ch_[i];
        const double y = volts[i] / vpu * gain;

        float a1 = 0.0f, b1 = 0.0f;
        st.os1.up(static_cast<float>(y), a1, b1);
        const std::array<float, 2> half{a1, b1};
        std::array<float, 2> down{};
        for (std::size_t h = 0; h < 2; ++h) {
          float a2 = 0.0f, b2 = 0.0f;
          st.os2.up(half[h], a2, b2);
          const double wa = st.stage.process(a2 * vpu) / vpu, wb = st.stage.process(b2 * vpu) / vpu;
          down[h] = st.os2.down(static_cast<float>(wa), static_cast<float>(wb));
        }
        const double out = st.os1.down(down[0], down[1]);

        const double d = st.dry.process(static_cast<float>(dry[i]));
        const double share = mix * wet;
        const double mixed = d * (1.0 - share) + out * share;
        a.channel(c)[f] = static_cast<float>(mixed);
        absSum += std::fabs(mixed);
      }
    }
  }

  float reduction = static_cast<float>(leveler_.reductionDb(0));
  if (channels == 2) reduction = std::max(reduction, static_cast<float>(leveler_.reductionDb(1)));
  reduction_.store(reduction, std::memory_order_relaxed);

  const double meanAbs = absSum / static_cast<double>(frames * channels);
  output_.store(static_cast<float>(lacomp::dbmOfPeak(meanAbs * std::numbers::pi * 0.5)), std::memory_order_relaxed);
}

MeterInfo LaCompEffect::meterInfo(int index) const {
  if (index == 0) return {"reduction", "Reduction", "dB", 0.0f, 40.0f, true};
  if (index == 1) return {"output", "Output", "dBm", -20.0f, 30.0f, false};
  return {};
}

float LaCompEffect::meterValue(int index) const {
  if (index == 0) return gainReductionDb();
  if (index == 1) return outputDbm();
  return 0.0f;
}

std::string LaCompEffect::parameterText(int index) const {
  const float n = param(index);
  switch (index) {
    case kPeakReduction: return std::to_string(std::lround(100.0f * n));
    case kGain: return std::to_string(std::lround(100.0f * n));
    case kLimit: return n > 0.5f ? "Limit" : "Compress";
    case kMeter:
      switch (meterModeOf(n)) {
        case kMeterOutput10: return "Output +10";
        case kMeterOutput4: return "Output +4";
        default: return "Gain Reduction";
      }
    case kPower:
    case kLink: return fx::formatOnOff(n);
    case kEmphasis: return n < 0.005f ? "flat" : fx::formatDb(emphasisDb(n));
    case kMix: return fx::formatPercent(n);
    default: return AudioProcessor::parameterText(index);
  }
}

float LaCompEffect::parameterValueAt(int index, float n) const {
  switch (index) {
    case kPeakReduction: return 100.0f * std::clamp(n, 0.0f, 1.0f);
    case kGain:
    case kMix: return 100.0f * std::clamp(n, 0.0f, 1.0f);
    case kLimit:
    case kPower:
    case kLink: return n > 0.5f ? 1.0f : 0.0f;
    case kMeter: return static_cast<float>(meterModeOf(n));
    case kEmphasis: return emphasisDb(n);
    default: return AudioProcessor::parameterValueAt(index, n);
  }
}

}
