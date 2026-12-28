#include "analogpack/devices/tubeeq/TubeEqEffect.h"

#include "analogpack/core/Denormals.h"
#include "analogpack/core/Dsp.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace analogpack {
namespace {
constexpr float kPotSmoothMs = 30.0f;
constexpr float kGainSmoothMs = 20.0f;

enum Pot { kPotLowBoost, kPotLowAtten, kPotHighBoost, kPotBandwidth, kPotHighAtten };

bool sameSwitches(const tubeeq::Controls& a, const tubeeq::Controls& b) {
  return a.lowFreq == b.lowFreq && a.highFreq == b.highFreq && a.highAttenFreq == b.highAttenFreq;
}

tubeeq::Controls withPots(tubeeq::Controls c, const std::array<float, 5>& pots) {
  c.lowBoost = pots[kPotLowBoost];
  c.lowAtten = pots[kPotLowAtten];
  c.highBoost = pots[kPotHighBoost];
  c.bandwidth = pots[kPotBandwidth];
  c.highAtten = pots[kPotHighAtten];
  return c;
}

}

tubeeq::Controls TubeEqEffect::controlsOf(const std::array<float, kParamCount>& v) {
  tubeeq::Controls c;
  c.lowFreq = lowFreqOf(v[kLowFreq]);
  c.highFreq = highFreqOf(v[kHighFreq]);
  c.highAttenFreq = highAttenFreqOf(v[kHighAttenFreq]);
  c.bandwidth = v[kBandwidth];

  const bool in = v[kEqIn] > 0.5f;
  c.lowBoost = in ? v[kLowBoost] : 0.0;
  c.lowAtten = in ? v[kLowAtten] : 0.0;
  c.highBoost = in ? v[kHighBoost] : 0.0;
  c.highAtten = in ? v[kHighAtten] : 0.0;
  return c;
}

TubeEqEffect::TubeEqEffect(PluginDescription desc)
    : EffectBase(std::move(desc),
                 {
                     {"lowFreq", "Low frequency", "Hz", fx::stepValue(2, tubeeq::kLowFreqCount),
                      tubeeq::kLowFreqCount},
                     {"lowBoost", "Low boost", "", 0.0f, 0},
                     {"lowAtten", "Low cut", "", 0.0f, 0},
                     {"highFreq", "High frequency", "kHz", fx::stepValue(4, tubeeq::kHighFreqCount),
                      tubeeq::kHighFreqCount},
                     {"highBoost", "High boost", "", 0.0f, 0},
                     {"bandwidth", "Bandwidth", "", 0.5f, 0},
                     {"highAttenFreq", "High cut frequency", "kHz", fx::stepValue(1, tubeeq::kHighAttenFreqCount),
                      tubeeq::kHighAttenFreqCount},
                     {"highAtten", "High cut", "", 0.0f, 0},
                     {"drive", "Tube", "dB", 0.0f, 0},
                     {"output", "Output", "dB", 0.5f, 0},
                     {"eqIn", "EQ", "", 1.0f, 2},
                     {"mix", "Mix", "%", 1.0f, 0},
                 }) {}

void TubeEqEffect::prepare(const ProcessSetup& setup) {
  storeSetup(setup);

  for (tubeeq::PassiveNetwork& n : net_) n.setSampleRate(4.0 * sampleRate_);
  for (Channel& c : ch_) c.tube.prepare(4.0 * sampleRate_);
  for (Smoother& s : pots_) s.prepare(sampleRate_, kPotSmoothMs);
  drive_.prepare(sampleRate_, kGainSmoothMs);
  output_.prepare(sampleRate_, kGainSmoothMs);
  mix_.prepare(sampleRate_, 10.0f);
  for (Channel& c : ch_) c.dry.setDelay(dyn::kLinearLatency4x);
  makeup_ = 1.0 / tubeeq::PassiveNetwork::flatGain();
  fadeLength_ = std::max(1, static_cast<int>(std::lround(kFadeMs * 0.001 * sampleRate_)));
  reset();
}

void TubeEqEffect::reset() {
  for (Channel& c : ch_) {
    c.net = {};
    c.os1.reset();
    c.os2.reset();
    c.dry.reset();
    c.tube.reset();
  }
  fadeLeft_ = 0;
  quietBlocks_ = 0;
  quietFrames_ = 0;
  idle_ = false;
  fresh_ = true;
}

void TubeEqEffect::process(ProcessContext& ctx) {
  ScopedNoDenormals noDenormals;
  AudioBuffer& a = ctx.audio;
  const int frames = a.frames;
  if (frames <= 0) return;

  std::array<float, kParamCount> p{};
  for (int i = 0; i < kParamCount; ++i) p[static_cast<std::size_t>(i)] = param(i);
  const tubeeq::Controls target = controlsOf(p);
  const std::array<float, kPots> potTargets{static_cast<float>(target.lowBoost), static_cast<float>(target.lowAtten),
                                            static_cast<float>(target.highBoost), static_cast<float>(target.bandwidth),
                                            static_cast<float>(target.highAtten)};
  for (std::size_t i = 0; i < kPots; ++i) pots_[i].setTarget(potTargets[i]);
  const float driveGain = dbToGain(driveDb(p[kDrive]));
  drive_.setTarget(driveGain);
  output_.setTarget(dbToGain(outputDb(p[kOutput])));
  mix_.setTarget(std::clamp(param(kMix), 0.0f, 1.0f));
  if (fresh_) {
    mix_.reset(mix_.target());
    for (Smoother& s : pots_) s.reset(s.target());
    drive_.reset(drive_.target());
    output_.reset(output_.target());
    applied_ = potTargets;
    net_[0].configure(target);
    fadeLeft_ = 0;
    fresh_ = false;
  }

  const int channels = std::min(a.numChannels, 2);
  float inPeak = 0.0f;
  for (int c = 0; c < channels; ++c) {
    const float* s = a.channel(c);
    for (int f = 0; f < frames; ++f) inPeak = std::max(inPeak, std::fabs(s[f]));
  }

  if (inPeak < kQuiet && idle_) {
    for (Smoother& sm : pots_) sm.reset(sm.target());
    drive_.reset(drive_.target());
    output_.reset(output_.target());
    mix_.reset(mix_.target());
    applied_ = potTargets;
    net_[0].configure(target);
    fadeLeft_ = 0;
    for (int c = 0; c < channels; ++c) std::fill(a.channel(c), a.channel(c) + frames, 0.0f);
    return;
  }
  idle_ = false;

  float outPeak = 0.0f;
  for (int start = 0; start < frames; start += kControlStep) {
    const int n = std::min(kControlStep, frames - start);
    std::array<float, kPots> now{};
    bool moved = false;
    for (std::size_t i = 0; i < kPots; ++i) {
      now[i] = pots_[i].advance(n);
      moved = moved || std::fabs(now[i] - applied_[i]) > 1e-6f;
    }
    if (fadeLeft_ == 0 && !sameSwitches(net_[0].controls(), target)) {
      net_[1].configure(withPots(target, now));
      if (moved) net_[0].configure(withPots(net_[0].controls(), now));
      for (Channel& c : ch_) c.net[1] = c.net[0];
      fadeLeft_ = fadeLength_;
      applied_ = now;
    } else if (moved) {
      net_[0].configure(withPots(net_[0].controls(), now));
      if (fadeLeft_ > 0) net_[1].configure(withPots(net_[1].controls(), now));
      applied_ = now;
    }

    for (int f = start; f < start + n; ++f) {
      const double drive = drive_.next();
      const double out = output_.next() / drive;
      float mix = mix_.next();
      if (mix_.target() <= 0.0f && mix_.settled(1e-6f)) mix = 0.0f;
      if (mix_.target() >= 1.0f && mix_.settled(1e-4f)) mix = 1.0f;
      double w = 0.0;
      if (fadeLeft_ > 0) w = 1.0 - static_cast<double>(fadeLeft_) / static_cast<double>(fadeLength_);
      for (int c = 0; c < channels; ++c) {
        Channel& st = ch_[static_cast<std::size_t>(c)];
        float* s = a.channel(c);

        const double gain = makeup_ * drive;
        auto stage = [&](float x) {
          double y = net_[0].process(st.net[0], x);
          if (fadeLeft_ > 0) y += w * (net_[1].process(st.net[1], x) - y);
          return static_cast<float>(st.tube.process(y * gain));
        };
        float a1 = 0.0f, b1 = 0.0f;
        st.os1.up(s[f], a1, b1);
        const std::array<float, 2> half{a1, b1};
        std::array<float, 2> down{};
        for (std::size_t h = 0; h < 2; ++h) {
          float a2 = 0.0f, b2 = 0.0f;
          st.os2.up(half[h], a2, b2);
          const float wa = static_cast<float>(stage(a2) * out);
          const float wb = static_cast<float>(stage(b2) * out);
          down[h] = st.os2.down(wa, wb);
        }
        const float wet = st.os1.down(down[0], down[1]);
        const float dry = st.dry.process(s[f]);
        s[f] = dry * (1.0f - mix) + wet * mix;
        outPeak = std::max(outPeak, std::fabs(s[f]));
      }
      if (fadeLeft_ > 0 && --fadeLeft_ == 0) {
        std::swap(net_[0], net_[1]);
        for (Channel& c : ch_) std::swap(c.net[0], c.net[1]);
      }
    }
  }

  const bool quiet = inPeak < kQuiet && outPeak < kQuiet;
  quietBlocks_ = quiet ? quietBlocks_ + 1 : 0;
  quietFrames_ = quiet ? std::min(quietFrames_ + frames, 1 << 20) : 0;
  if (quietBlocks_ >= 2 && quietFrames_ > dyn::kLinearLatency4x) {
    for (Channel& c : ch_) {
      c.net = {};
      c.os1.reset();
      c.os2.reset();
      c.dry.reset();
      c.tube.reset();
    }
    idle_ = true;
  }
}

bool TubeEqEffect::frequencyResponse(const float* hz, float* db, int count) const {
  std::array<float, kParamCount> p{};
  for (int i = 0; i < kParamCount; ++i) p[static_cast<std::size_t>(i)] = param(i);
  const tubeeq::Controls c = controlsOf(p);
  const double flat = tubeeq::PassiveNetwork::flatGain();
  for (int i = 0; i < count; ++i) {
    const double g = std::abs(tubeeq::PassiveNetwork::analogResponse(c, hz[i])) / flat;
    db[i] = static_cast<float>(fx::DryWet::responseDb(20.0 * std::log10(std::max(g, 1e-9)), param(kMix)));
  }
  return true;
}

std::string TubeEqEffect::parameterText(int index) const {
  const float n = param(index);
  char buf[32];
  switch (index) {
    case kLowFreq: std::snprintf(buf, sizeof buf, "%d Hz", tubeeq::lowFreqHz(lowFreqOf(n))); return buf;
    case kHighFreq: std::snprintf(buf, sizeof buf, "%d kHz", tubeeq::highFreqKhz(highFreqOf(n))); return buf;
    case kHighAttenFreq:
      std::snprintf(buf, sizeof buf, "%d kHz", tubeeq::highAttenFreqKhz(highAttenFreqOf(n)));
      return buf;
    case kLowBoost:
    case kLowAtten:
    case kHighBoost:
    case kBandwidth:
    case kHighAtten: return fx::formatNumber(10.0f * n, 1);
    case kDrive: return fx::formatDb(driveDb(n), false);
    case kOutput: return fx::formatDb(outputDb(n));
    case kEqIn: return n > 0.5f ? "On" : "Off";
    default: return AudioProcessor::parameterText(index);
  }
}

float TubeEqEffect::parameterValueAt(int index, float n) const {
  switch (index) {
    case kLowFreq: return static_cast<float>(tubeeq::lowFreqHz(lowFreqOf(n)));
    case kHighFreq: return static_cast<float>(tubeeq::highFreqKhz(highFreqOf(n)));
    case kHighAttenFreq: return static_cast<float>(tubeeq::highAttenFreqKhz(highAttenFreqOf(n)));
    case kLowBoost:
    case kLowAtten:
    case kHighBoost:
    case kBandwidth:
    case kHighAtten: return 10.0f * std::clamp(n, 0.0f, 1.0f);
    case kDrive: return driveDb(n);
    case kOutput: return outputDb(n);
    case kEqIn: return n > 0.5f ? 1.0f : 0.0f;
    default: return AudioProcessor::parameterValueAt(index, n);
  }
}

}
