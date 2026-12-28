#include "analogpack/eq/EqModel.h"
#include "analogpack/eq/parts/ClassAParts.h"
#include "analogpack/eq/parts/ClassAStage.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace analogpack::channeleq {
namespace {
enum : int {
  kTrim, kHp, kLp,
  kHfGain, kHfFreq, kHfPeak,
  kHmGain, kHmFreq, kHmHiQ,
  kLmGain, kLmFreq, kLmHiQ,
  kLfGain, kLfFreq, kLfPeak,
  kEql, kPhase, kCount
};

constexpr double kInputPrimaryOhm = 2 * 175.0 + 50.0, kInputHenry = 40.0, kInputFluxLimit = 0.12;

constexpr int kTrimSteps = 8, kTrimZero = 3;
constexpr double kFoot = 1.0 / (1.0 / 100.0 + 1.0 / 2200.0);
constexpr std::array<double, 6> kTap = {kFoot, kFoot + 75.0, kFoot + 205.0, kFoot + 445.0, kFoot + 862.0, kFoot + 1612.0};
double trimGain(int step) {
  const double tap = kTap[static_cast<std::size_t>(std::min(step, 5))] / kTap[kTrimZero];
  return tap * std::pow(10.0, 0.25 * std::max(0, step - 5));
}

constexpr double kOutputGain = 1.0 + 7500.0 / 3900.0, kOutputRatio = 2.0, kLineOhm = 600.0, kOutputOhm = 75.0;
constexpr double kOutputLoadOhm = 1.0 / (1.0 / 100.0 + kOutputRatio * kOutputRatio / (kLineOhm + kOutputOhm));
constexpr double kOutputCouplingHz = 0.5 / (2.0 * kClassAPi * kOutputLoadOhm * 470e-6);
constexpr double kOutputLow = -10.7, kOutputHigh = 9.7;

constexpr double kOutputPrimaryOhm = 3.0, kOutputHenry = 0.3, kOutputFluxLimit = 0.19;

constexpr double kStageVolts = kClassAVolts * (kLineOhm + kOutputOhm) / kLineOhm / (kOutputRatio * kOutputGain);
constexpr double kInputRatio = kStageVolts / kClassAVolts;

constexpr double kTopHz = 35e3;
constexpr double kStageLow = -11.4, kStageHigh = 10.6;

constexpr double kNone = 1e-12;
constexpr std::array<double, 6> kHpHz = {0.0, 27.0, 47.0, 82.0, 150.0, 270.0};
constexpr std::array<double, 6> kHpFirst = {71.9e3, 24.9e3, 12.9e3, 6.1e3, 2.2e3, 0.0};
constexpr std::array<double, 6> kHpSecond = {289.2e3, 69.2e3, 36.2e3, 18.2e3, 6.2e3, 0.0};
constexpr std::array<double, 6> kHpThird = {159.4e3, 39.4e3, 21.4e3, 10.4e3, 3.6e3, 0.0};
constexpr std::array<double, 6> kLpHz = {3900.0, 5600.0, 8200.0, 12000.0, 18000.0, kOffHz};
constexpr std::array<double, 6> kLpFirst = {5360.0, 3560.0, 2260.0, 1440.0, 820.0, 0.0};
constexpr std::array<double, 6> kLpSecond = {8200.0, 5500.0, 3500.0, 2300.0, 1200.0, 0.0};
constexpr std::array<double, 6> kLpThird = {7320.0, 4920.0, 3120.0, 1920.0, 1100.0, 0.0};

constexpr std::array<double, 6> kHfHz = {0.0, 3300.0, 4700.0, 6800.0, 10000.0, 15000.0};

constexpr std::array<double, 6> kHfFarad = {kNone, 72e-9, 50e-9, 35e-9, 25e-9, 15e-9};
constexpr std::array<double, 6> kHfBridge = {kNone, 7.18e-9, 4.98e-9, 3.48e-9, 2.48e-9, 1.8e-9};

constexpr std::array<double, 11> kHmHz = {0.0, 1500.0, 1800.0, 2200.0, 2700.0, 3300.0, 3900.0, 4700.0, 5600.0, 6800.0, 8200.0};
constexpr std::array<double, 11> kHmFarad = {15e-9, 15e-9, 10e-9, 6.8e-9, 6.8e-9, 4.7e-9, 3.3e-9, 3.9e-9, 2.7e-9, 2.7e-9, 1.8e-9};
constexpr std::array<double, 11> kHmHenry = {0.767, 0.767, 0.767, 0.767, 0.504, 0.504, 0.504, 0.2966, 0.2966, 0.206, 0.206};
constexpr std::array<double, 11> kLmHz = {0.0, 220.0, 270.0, 330.0, 390.0, 470.0, 560.0, 680.0, 820.0, 1000.0, 1200.0};
constexpr std::array<double, 11> kLmFarad = {100e-9, 100e-9, 68e-9, 47e-9, 47e-9, 33e-9, 22e-9, 26.7e-9, 17.7e-9, 18.3e-9, 12.2e-9};
constexpr std::array<double, 11> kLmHenry = {5.10, 5.10, 5.10, 5.10, 3.56, 3.56, 3.56, 2.09, 2.09, 1.41, 1.41};
constexpr std::array<double, 11> kLmTapOhm = {3000.0, 3000.0, 3000.0, 3000.0, 3300.0, 3300.0, 3300.0, 3300.0, 3300.0, 3600.0, 3600.0};
constexpr double kHmHiQOhm = 4300.0, kHmLowQOhm = 4300.0 + 6800.0, kLmLowQExtraOhm = 6200.0;

constexpr std::array<double, 6> kLfHz = {0.0, 33.0, 56.0, 100.0, 180.0, 330.0};
constexpr std::array<double, 6> kLfFarad = {775e-9, 775e-9, 445e-9, 225e-9, 125e-9, 68e-9};
constexpr std::array<double, 6> kLfSeries = {3.2e-6, 3.2e-6, 1.7e-6, 1.02e-6, 0.55e-6, 0.33e-6};

struct Spread {
  double hf = 1.0, hfOut = 1.0, hmC = 1.0, hmL = 1.0, lmC = 1.0, lmL = 1.0, lf = 1.0, lfOut = 1.0, hp = 1.0, lp = 1.0;
};

constexpr int kStageParts = 6, kFilterParts = 6, kPairParts = 2 * kStageParts;
using HighBand = ClipStage<kStageParts>;
using LowerBand = ClipStage<kStageParts, true>;
using LowBand = ClipStage<kStageParts, false, true>;
using PairNet = StateSpace<kPairParts, 1, 1>;
using FilterNet = StateSpace<kFilterParts, 1, 1>;

struct Amplifier {
  int sum, out, collector, power;

  template <typename Nodes>
  void clip(Nodes& n) const {
    n.inject(1, kGnd, collector);
    n.probe(0, power);
    n.probe(1, out);
  }
};
template <typename Nodes>
Amplifier amplifier(Nodes& n, bool midFeedback) {
  constexpr double kFirst = 0.234e-3 / kThermalVolts, kSecond = 0.415e-3 / kThermalVolts, kBeta = 450.0;
  const int sum = n.node(), out = n.node(), emitter = n.node(), base = n.node(), collector = n.node(), power = n.node();
  n.c(sum, emitter, 22e-6);
  n.r(emitter, kGnd, 1.0 / kFirst);
  n.drive(emitter, base, kFirst);
  n.r(base, kGnd, 1.0 / (1.0 / 2700.0 + kSecond / kBeta));
  n.drive(base, collector, -kSecond);
  n.r(collector, kGnd, 47e3);
  n.c(base, collector, 100e-12);
  n.follower(collector, power, 2.0, 1.0 + 2200.0 / 560.0);
  n.c(power, out, 150e-6);
  n.r(out, kGnd, 10e3);
  if (midFeedback) {
    const int half = n.node(), foot = n.node();
    n.r(emitter, half, 7500.0);
    n.r(half, power, 7500.0);
    n.r(half, foot, 3600.0);
    n.c(foot, kGnd, 22e-6);
  } else {
    n.r(emitter, power, 15e3);
  }
  return {sum, out, collector, power};
}

void highStage(double rate, double gain, double farad, double bridge, const Spread& s, decltype(HighBand::net)& f) {
  Nodal<kStageParts, 2, 2> n(rate);
  const Amplifier amp = amplifier(n, false);
  n.r(kIn, amp.sum, 15e3);
  const int left = n.node(), a = n.node(), b = n.node(), right = n.node();
  n.r(kIn, left, 620.0);
  n.c(left, a, n.warped(farad * s.hf, 9e3));
  n.r(a, amp.sum, 10e3 * (1.0 - gain) + 1.0);
  n.r(amp.sum, b, 10e3 * gain + 1.0);
  n.c(b, right, n.warped(farad * s.hfOut, 9e3));
  n.r(right, amp.out, 620.0);
  n.c(left, right, n.warped(bridge, 14e3));
  amp.clip(n);
  n.build(f);
}

struct MidParts {
  double henry = 1.0, farad = 1e-7;
  double ohm = 1e4;
  double open = 0.0;
};
template <typename Nodes>
Amplifier midBand(Nodes& n, int in, double gain, const MidParts& p, double spreadL, double spreadC) {
  const Amplifier amp = amplifier(n, true);
  n.r(in, amp.sum, 30e3);
  const int wiper = n.node(), join = n.node(), coil = n.node();
  n.r(in, wiper, 10e3 * (1.0 - gain) + 1.0);
  n.r(wiper, amp.out, 10e3 * gain + 1.0);
  double l = p.henry * spreadL, c = p.farad * spreadC;
  n.warpResonance(l, c, std::min(12e3, 1.0 / (kClassAPi * std::sqrt(l * c))));
  n.c(wiper, join, c);
  n.l(join, coil, l);

  n.r(coil, amp.sum, p.ohm + 65.0 * std::sqrt(p.henry) + p.open);
  return amp;
}
void upperStage(double rate, double gain, const MidParts& p, double spreadL, double spreadC, decltype(HighBand::net)& f) {
  Nodal<kStageParts, 2, 2> n(rate);
  midBand(n, kIn, gain, p, spreadL, spreadC).clip(n);
  n.build(f);
}
void lowerStage(double rate, double gain, const MidParts& p, double spreadL, double spreadC, decltype(LowerBand::net)& f) {
  Nodal<kStageParts, 3, 2> n(rate);
  const Amplifier amp = midBand(n, kIn, gain, p, spreadL, spreadC);
  amp.clip(n);
  n.inject(2, amp.out, kGnd);
  n.build(f);
}

struct LowParts {
  double farad = 1e-7, series = 1e-6;
  double shelf = 1.0;
  double off = 1e8;
};
constexpr double kLowInputOhm = 620.0;
struct LowNodes {
  Amplifier amp;
  int left;
};
template <typename Nodes>
LowNodes lowBand(Nodes& n, int in, double gain, const LowParts& p, const Spread& s) {
  const Amplifier amp = amplifier(n, false);
  n.r(in, amp.sum, 15e3);
  const int left = n.node(), wiper = n.node(), right = n.node();
  const auto half = [&p](double part) { return 1.0 / (1.0 / (10e3 * part + 1.0) + 1.0 / p.off); };
  n.r(in, left, kLowInputOhm);
  n.r(left, wiper, half(1.0 - gain));
  n.r(wiper, right, half(gain));
  n.r(right, amp.out, 620.0);
  n.c(left, wiper, p.farad * s.lf);
  n.c(wiper, right, p.farad * s.lfOut);
  n.c(wiper, amp.sum, p.series);
  n.r(wiper, amp.sum, p.shelf);
  return {amp, left};
}
void lowStage(double rate, double gain, const LowParts& p, const Spread& s, decltype(LowBand::net)& f) {
  Nodal<kStageParts, 2, 3> n(rate);
  const LowNodes low = lowBand(n, kIn, gain, p, s);
  low.amp.clip(n);
  n.probe(2, kIn, low.left, 1.0 / kLowInputOhm);
  n.build(f);
}
void lowerPair(double rate, double midGain, const MidParts& mid, double lowGain, const LowParts& low, PairNet& f) {
  Nodal<kPairParts, 1, 1, 24> n(rate);
  const Amplifier first = midBand(n, kIn, midGain, mid, 1.0, 1.0);
  n.probe(0, lowBand(n, first.out, lowGain, low, {}).amp.out);
  n.build(f);
}

struct FilterOhms {
  double hpFirst = 0.0, hpSecond = 0.0, hpThird = 0.0, lpFirst = 0.0, lpSecond = 0.0, lpThird = 0.0;
};
constexpr double kFollowerOhm = 3.0;
void filterStage(double rate, const FilterOhms& o, const Spread& s, FilterNet& f) {
  Nodal<kFilterParts, 1, 1> n(rate);
  const double hp = 150e-9 * s.hp;
  const int a = n.node(), b = n.node(), high = n.node();
  n.c(kIn, a, hp);
  n.r(a, high, 2700.0 + o.hpFirst);
  n.c(a, b, hp);
  n.r(b, kGnd, 7500.0 + o.hpSecond);
  n.follower(b, high, kFollowerOhm);
  const int c = n.node(), d = n.node(), low = n.node();
  constexpr double hz = 15.8e3;
  n.r(high, c, 430.0 + o.lpFirst);
  n.c(c, low, n.warped(10e-9 * s.lp, hz));
  n.r(c, d, 470.0 + o.lpSecond);
  n.c(d, kGnd, n.warped(3.3e-9 * s.lp, hz));
  n.follower(d, low, kFollowerOhm);
  const int e = n.node(), buffered = n.node(), out = n.node();
  n.c(low, e, hp);
  n.r(e, kGnd, 4300.0 + o.hpThird);
  n.follower(e, buffered, kFollowerOhm);
  n.r(buffered, out, 620.0 + o.lpThird);
  n.c(out, kGnd, n.warped(3.3e-9 * s.lp, hz));
  n.probe(0, out);
  n.build(f);
}

constexpr double coreCorner(double ohm, double henry) { return ohm / (2.0 * kClassAPi * henry); }
constexpr double kInputCorner = coreCorner(kInputPrimaryOhm, kInputHenry);
constexpr double kOutputCorner = coreCorner(kOutputPrimaryOhm, kOutputHenry);

int innerOversampling(double sampleRate, int oversampling) { return std::clamp(oversampling, sampleRate < 60e3 ? 8 : 4, 8); }

constexpr double kOpen = 1e8, kClosed = 1.0;

struct Parts {
  FilterOhms filter;
  double hfFarad, hfBridge;
  MidParts upper, lower;
  LowParts low;

  explicit Parts(const float* p) {
    const auto step = [p](int control, int steps) { return static_cast<std::size_t>(stepOf(p[control], steps)); };
    const std::size_t hp = step(kHp, 6), lp = step(kLp, 6), hf = step(kHfFreq, 6), hm = step(kHmFreq, 11), lm = step(kLmFreq, 11),
                      lf = step(kLfFreq, 6);
    filter = {kHpFirst[hp], kHpSecond[hp], kHpThird[hp], kLpFirst[lp], kLpSecond[lp], kLpThird[lp]};
    hfFarad = kHfFarad[hf];
    hfBridge = p[kHfPeak] >= 0.5f ? kHfBridge[hf] : kNone;
    upper = {kHmHenry[hm], kHmFarad[hm], p[kHmHiQ] >= 0.5f ? kHmHiQOhm : kHmLowQOhm, hm == 0 ? kOpen : 0.0};
    lower = {kLmHenry[lm], kLmFarad[lm], kLmTapOhm[lm] + (p[kLmHiQ] >= 0.5f ? 0.0 : kLmLowQExtraOhm), lm == 0 ? kOpen : 0.0};
    low = {kLfFarad[lf], kLfSeries[lf], p[kLfPeak] >= 0.5f ? kOpen : kClosed, lf == 0 ? kClosed : kOpen};
  }
};

struct Curves {
  CurveGrid grid;
  std::vector<double> rest;
  StageCurve<kFilterParts, 2> filter;
  StageCurve<kStageParts, 3> high, upper;
  StageCurve<kPairParts, 6> lower;
};

void setGrid(Curves& s, double sampleRate, int factor, const double* hz, int count) {
  if (!s.grid.same(sampleRate, factor)) s = {};
  const TopEnd top(sampleRate * factor, kTopHz);
  s.rest.resize(static_cast<std::size_t>(count));
  const bool changed = s.grid.set(sampleRate, factor, hz, count, [&](std::size_t i, double f, double phase) {
    const auto core = [f](double corner) { return 1.0 / (1.0 + corner * corner / (f * f)); };
    s.rest[i] = core(kInputCorner) * core(kOutputCorner) * core(kOutputCouplingHz) * top.power(phase);
  });
  if (!changed) return;
  s.filter.gridChanged();
  s.high.gridChanged();
  s.upper.gridChanged();
  s.lower.gridChanged();
}

void rawPower(const float* p, double sampleRate, int factor, const double* hz, int count, double* power) {
  if (count <= 0) return;
  static thread_local Curves s;
  setGrid(s, sampleRate, factor, hz, count);
  const double rate = sampleRate * factor, level = trimGain(stepOf(p[kTrim], kTrimSteps));
  const auto n = static_cast<std::size_t>(count);
  for (std::size_t i = 0; i < n; ++i) power[i] = s.rest[i] * level * level;
  if (p[kEql] < 0.5f) return;
  const Parts parts(p);
  const auto unit = [p](int control) { return static_cast<double>(std::clamp(p[control], 0.0f, 1.0f)); };
  const auto apply = [&](const std::vector<double>& curve) {
    for (std::size_t i = 0; i < n; ++i) power[i] *= curve[i];
  };
  const auto step = [p](int control, int steps) { return static_cast<float>(stepOf(p[control], steps)); };
  const auto flag = [p](int control) { return p[control] >= 0.5f ? 1000.0f : 0.0f; };
  const std::vector<D2>&re = s.grid.re, &im = s.grid.im;
  const auto stage = [&](StageCurve<kStageParts, 3>& curve, const std::array<float, 3>& key, auto build) {
    apply(curve.get(key, re, im, [&](PowerResponse<kStageParts>& r) {
      decltype(HighBand::net) f;
      build(f);
      r.set(f, 1);
    }));
  };
  apply(s.filter.get({step(kHp, 6), step(kLp, 6)}, re, im, [&](PowerResponse<kFilterParts>& r) {
    FilterNet f;
    filterStage(rate, parts.filter, {}, f);
    r.set(f, 0);
  }));
  stage(s.high, {p[kHfGain], step(kHfFreq, 6), flag(kHfPeak)},
        [&](auto& f) { highStage(rate, unit(kHfGain), parts.hfFarad, parts.hfBridge, {}, f); });
  stage(s.upper, {p[kHmGain], step(kHmFreq, 11), flag(kHmHiQ)},
        [&](auto& f) { upperStage(rate, unit(kHmGain), parts.upper, 1.0, 1.0, f); });
  apply(s.lower.get({p[kLmGain], step(kLmFreq, 11), flag(kLmHiQ), p[kLfGain], step(kLfFreq, 6), flag(kLfPeak)}, re, im,
                    [&](PowerResponse<kPairParts>& r) {
                      PairNet f;
                      lowerPair(rate, unit(kLmGain), parts.lower, unit(kLfGain), parts.low, f);
                      r.set(f, 0);
                    }));
}

constexpr std::array<float, kCount> kNeutral = {stepPosition(kTrimZero, kTrimSteps), 0.0f, 1.0f, 0.5f, 0.0f, 0.0f, 0.5f, 0.0f, 0.0f,
                                                0.5f, 0.0f, 0.0f, 0.5f, 0.0f, 0.0f, 1.0f, 0.0f};

double unity() {
  static const double gain = [] {
    const double hz = 1000.0;
    double power = 1.0;
    rawPower(kNeutral.data(), 48000.0, 8, &hz, 1, &power);
    return 1.0 / std::sqrt(power);
  }();
  return gain;
}

void response(const float* p, const ResponseSetup& setup, const double* hz, int count, double* db) {
  rawPower(p, setup.sampleRate, innerOversampling(setup.sampleRate, setup.oversampling), hz, count, db);
  const double scale = unity() * unity();
  for (int i = 0; i < count; ++i) db[i] = 10.0 * std::log10(db[i] * scale + 1e-24);
}

class ClassA81Kernel final : public Kernel {
public:
  explicit ClassA81Kernel(const KernelSetup& s) : sampleRate_(s.sampleRate) {
    oversampler_.prepare(innerOversampling(s.sampleRate, s.oversampling), s.sampleRate);
    rate_ = s.sampleRate * oversampler_.factor();
    if (s.tolerances) {
      std::uint32_t seed = s.seed * 2654435761u + 81u;
      for (double* v : {&spread_.hf, &spread_.hfOut, &spread_.hmC, &spread_.hmL, &spread_.lmC, &spread_.lmL, &spread_.lf,
                        &spread_.lfOut, &spread_.hp, &spread_.lp}) {
        seed = seed * 1664525u + 1013904223u;
        *v = 1.0 + 0.05 * (static_cast<double>(seed >> 8) / 8388608.0 - 1.0);
      }
    }
    const TopEnd top(rate_, kTopHz);
    topB_ = both(top.b0);
    topA1_ = both(top.a1);
    topA2_ = both(top.a2);
    eachStage([this](auto& stage) { stage.limits = stageLimits_; });
    outScale_ = unity() / (kInputRatio * kOutputGain * kClassAVolts);
    reset();
  }

  int latencyFrames() const override { return oversampler_.latencyFrames(); }

  void reset() override {
    oversampler_.reset();
    clearEq();
    inputFlux_ = inputBefore_ = outputFlux_ = outputBefore_ = coupling_ = top1_ = top2_ = D2{};
    fresh_ = true;
    until_ = 0;
    overload_ = false;
  }

  void set(int control, float position) override { target_[static_cast<std::size_t>(control)] = position; }

  void process(const float* const* in, float* const* out, int channels, int frames) override {
    peak_ = D2{};
    const float* left = in[0];
    const float* right = in[channels > 1 ? 1 : 0];
    for (int i = 0; i < frames; ++i) {
      if (--until_ < 0) {
        until_ = kControlFrames - 1;
        control();
      }
      const D2 x = D2{static_cast<double>(left[i]), static_cast<double>(right[i])} * kClassAVolts;
      const D2 y = oversampler_.tick(x, [this](D2 v) { return tick(v); });
      out[0][i] = static_cast<float>(y[0]);
      if (channels > 1) out[1][i] = static_cast<float>(y[1]);
    }
    overload_ = std::max(peak_[0], peak_[1]) > 0.9 * kOutputHigh;
  }

  bool overload() const override { return overload_; }

private:
  static constexpr int kControlFrames = 16;

  void clearEq() {
    eachStage([](auto& stage) { stage.reset(); });
    for (D2& x : filterState_) x = D2{};
  }

  template <typename Do>
  void eachStage(Do act) {
    act(high_);
    act(upper_);
    act(lower_);
    act(low_);
  }

  struct Mid {
    Glide gain, henry, farad, ohm, open;
    bool to(double position, const MidParts& p, double amount, bool jump) {
      const bool off = p.open > 0.0, wasOff = open.now >= std::log(1e7);
      bool moved = gain.to(position, amount, jump);
      if (!off || jump) {
        moved |= henry.to(std::log(p.henry), amount, jump || wasOff);
        moved |= farad.to(std::log(p.farad), amount, jump || wasOff);
      }
      moved |= ohm.to(std::log(p.ohm), amount, jump);
      moved |= open.to(std::log(p.open + 1.0), amount, jump);
      return moved || jump;
    }
    MidParts parts() const { return {std::exp(henry.now), std::exp(farad.now), std::exp(ohm.now), std::exp(open.now) - 1.0}; }
  };

  void control() {
    const auto at = [this](int c) { return static_cast<double>(target_[static_cast<std::size_t>(c)]); };
    const double slow = 1.0 - std::exp(-kControlFrames / (0.012 * sampleRate_));
    const double fast = 1.0 - std::exp(-kControlFrames / (0.004 * sampleRate_));
    const bool jump = fresh_;
    fresh_ = false;

    trim_.to(trimGain(stepOf(target_[kTrim], kTrimSteps)), slow, jump);
    phase_.to(at(kPhase) >= 0.5 ? -1.0 : 1.0, fast, jump);
    const bool wasOut = eql_.now <= 0.0;
    eql_.to(at(kEql) >= 0.5 ? 1.0 : 0.0, fast, jump);
    if (wasOut && eql_.now > 0.0 && !jump) clearEq();

    const Parts p(target_.data());

    const std::array<double, 6> ohms = {p.filter.hpFirst + 2700.0, p.filter.hpSecond + 7500.0, p.filter.hpThird + 4300.0,
                                        p.filter.lpFirst + 430.0, p.filter.lpSecond + 470.0, p.filter.lpThird + 620.0};
    bool filter = jump;
    for (std::size_t i = 0; i < ohms.size(); ++i) filter |= filterOhm_[i].to(std::log(ohms[i]), slow, jump);
    if (filter) {
      const auto ohm = [this](std::size_t i, double fixed) { return std::exp(filterOhm_[i].now) - fixed; };
      filterStage(rate_, {ohm(0, 2700.0), ohm(1, 7500.0), ohm(2, 4300.0), ohm(3, 430.0), ohm(4, 470.0), ohm(5, 620.0)}, spread_,
                  filterNet_);
    }

    bool high = hf_.to(at(kHfGain), slow, jump);
    high |= hfFarad_.to(std::log(p.hfFarad), slow, jump);
    high |= hfBridge_.to(std::log(p.hfBridge), slow, jump);
    if (high || jump) highStage(rate_, hf_.now, std::exp(hfFarad_.now), std::exp(hfBridge_.now), spread_, high_.net);

    if (hm_.to(at(kHmGain), p.upper, slow, jump)) upperStage(rate_, hm_.gain.now, hm_.parts(), spread_.hmL, spread_.hmC, upper_.net);
    if (lm_.to(at(kLmGain), p.lower, slow, jump)) lowerStage(rate_, lm_.gain.now, lm_.parts(), spread_.lmL, spread_.lmC, lower_.net);

    bool low = lf_.to(at(kLfGain), slow, jump);
    low |= lfFarad_.to(std::log(p.low.farad), slow, jump);
    low |= lfSeries_.to(std::log(p.low.series), slow, jump);
    low |= lfShelf_.to(std::log(p.low.shelf), slow, jump);
    low |= lfOff_.to(std::log(p.low.off), slow, jump);
    if (low || jump) {
      const LowParts parts = {std::exp(lfFarad_.now), std::exp(lfSeries_.now), std::exp(lfShelf_.now), std::exp(lfOff_.now)};
      lowStage(rate_, lf_.now, parts, spread_, low_.net);
    }
  }

  D2 filter(D2 in) {
    D2 out = filterNet_.d[0][0] * in;
    for (int k = 0; k < kFilterParts; ++k) out += filterNet_.c[0][k] * filterState_[k];
    advance(filterNet_, filterState_, {in});
    return out;
  }

  D2 tick(D2 v) {
    const double dt = 1.0 / rate_;

    D2 share = inputFlux_ * (1.0 / kInputFluxLimit);
    v -= inputFlux_ * (1.0 + share * share) * (kInputPrimaryOhm / kInputHenry);
    inputFlux_ += 0.5 * dt * (v + inputBefore_);
    inputBefore_ = v;

    v = stageLimits_(v * (kInputRatio * trim_.now));

    D2 y = v;
    if (eql_.now > 0.0) y += eql_.now * (low_.tick(lower_.tick(upper_.tick(high_.tick(filter(v))), low_.drawn())) - v);

    y *= kOutputGain;
    peak_ = vmax(peak_, vabs(y));
    y = outputLimits_(y);
    y -= coupling_;
    coupling_ += y * (2.0 * kClassAPi * kOutputCouplingHz * dt);
    share = outputFlux_ * (1.0 / kOutputFluxLimit);
    y -= outputFlux_ * (1.0 + share * share) * (kOutputPrimaryOhm / kOutputHenry);
    outputFlux_ += 0.5 * dt * (y + outputBefore_);
    outputBefore_ = y;

    y *= outScale_ * phase_.now;
    const D2 o = topB_ * y + top1_;
    top1_ = 2.0 * topB_ * y - topA1_ * o + top2_;
    top2_ = topB_ * y - topA2_ * o;
    return o;
  }

  double sampleRate_, rate_ = 192000.0, outScale_ = 1.0;
  Spread spread_;
  StereoOversampler oversampler_;
  HighBand high_, upper_;
  LowerBand lower_;
  LowBand low_;
  FilterNet filterNet_;
  D2 filterState_[kFilterParts] = {};
  SoftLimits stageLimits_{kStageLow, kStageHigh, 0.25}, outputLimits_{kOutputLow, kOutputHigh, 0.4};
  D2 inputFlux_{}, inputBefore_{}, outputFlux_{}, outputBefore_{}, coupling_{}, top1_{}, top2_{}, topB_{}, topA1_{}, topA2_{}, peak_{};
  std::array<float, kCount> target_ = kNeutral;
  std::array<Glide, 6> filterOhm_;
  Glide trim_, phase_, eql_, hf_, hfFarad_, hfBridge_, lf_, lfFarad_, lfSeries_, lfShelf_, lfOff_;
  Mid hm_, lm_;
  int until_ = 0;
  bool fresh_ = true, overload_ = false;
};

GainScale gainScale(int gain, int freq, int step, int steps, double hz) {
  std::array<float, kCount> p = kNeutral;
  p[static_cast<std::size_t>(freq)] = stepPosition(step, steps);
  return GainScale([&p, gain, hz](float position) {
    p[static_cast<std::size_t>(gain)] = position;
    double power = 1.0;
    rawPower(p.data(), 48000.0, 8, &hz, 1, &power);
    return 10.0 * std::log10(power);
  });
}
double hfDb(double p) {
  static const GainScale scale = gainScale(kHfGain, kHfFreq, 3, 6, 20e3);
  return scale.at(p);
}
double hmDb(double p) {
  static const GainScale scale = gainScale(kHmGain, kHmFreq, 5, 11, 3300.0);
  return scale.at(p);
}
double lmDb(double p) {
  static const GainScale scale = gainScale(kLmGain, kLmFreq, 6, 11, 560.0);
  return scale.at(p);
}
double lfDb(double p) {
  static const GainScale scale = gainScale(kLfGain, kLfFreq, 3, 6, 33.0);
  return scale.at(p);
}
double trimDb(double p) { return 20.0 * std::log10(trimGain(stepOf(static_cast<float>(p), kTrimSteps))); }
std::string trimText(double p) { return stepDbText((stepOf(static_cast<float>(p), kTrimSteps) - kTrimZero) * 5); }

template <const auto& kSteps>
double stepHz(double p) {
  return stepped(kSteps, p);
}
template <const auto& kSteps>
std::string stepText(double p) {
  return stepHzText(stepped(kSteps, p));
}
template <const auto& kSteps>
Control frequency(const char* id, const char* name, const char* longName, const char* laneName, float row, float column = 1.0f) {
  return {.id = id, .name = name, .longName = longName, .laneName = laneName, .unit = Unit::Hz, .value = stepHz<kSteps>,
          .def = 0.0f, .steps = static_cast<int>(kSteps.size()), .place = {column, row}, .text = stepText<kSteps>};
}
Control button(const char* id, const char* name, const char* longName, const char* laneName, float def, Place place) {
  return {.id = id, .name = name, .longName = longName, .laneName = laneName, .unit = Unit::None, .def = def, .isSwitch = true,
          .place = place};
}
Control gain(const char* id, const char* name, const char* longName, double (*value)(double), float row) {
  return {.id = id, .name = name, .longName = longName, .laneName = name, .value = value, .centered = true, .place = {0.0f, row}};
}

Model describe() {
  Model m;
  m.id = "classa81";
  m.name = "Class A 81";
  m.shortName = "A81";
  m.about = "Large 1970s transistor module: four stepped bands, two mids with inductor and Hi-Q, high-pass and low-pass";
  m.controls = {
      {.id = "classa81.trim", .name = "Trim", .longName = "Trim (preamp, 5 dB steps)", .laneName = "Trim", .value = trimDb,
       .def = kNeutral[kTrim], .steps = kTrimSteps, .place = {0.0f, 0.0f}, .text = trimText},
      frequency<kHpHz>("classa81.hpFreq", "HP", "High-pass, 18 dB/octave", "HP", 4.0f, 3.0f),
      frequency<kLpHz>("classa81.lpFreq", "LP", "Low-pass, 18 dB/octave", "LP", 1.0f, 3.0f),
      gain("classa81.hfGain", "HF", "Highs (active once a frequency is selected)", hfDb, 1.0f),
      frequency<kHfHz>("classa81.hfFreq", "Freq", "Highs - frequency", "HF Freq", 1.0f),
      button("classa81.hfPeak", "PK", "Highs: bell instead of shelf", "HF Peak", 0.0f, {2.0f, 1.0f}),
      gain("classa81.hmGain", "HMF", "High mids (active once a frequency is selected)", hmDb, 2.0f),
      frequency<kHmHz>("classa81.hmFreq", "Freq", "High mids - frequency", "HMF Freq", 2.0f),
      button("classa81.hmHiQ", "HQ", "High mids: narrower and stronger", "HMF Hi-Q", 0.0f, {2.0f, 2.0f}),
      gain("classa81.lmGain", "LMF", "Low mids (active once a frequency is selected)", lmDb, 3.0f),
      frequency<kLmHz>("classa81.lmFreq", "Freq", "Low mids - frequency", "LMF Freq", 3.0f),
      button("classa81.lmHiQ", "HQ", "Low mids: narrower and stronger", "LMF Hi-Q", 0.0f, {2.0f, 3.0f}),
      gain("classa81.lfGain", "LF", "Lows (active once a frequency is selected)", lfDb, 4.0f),
      frequency<kLfHz>("classa81.lfFreq", "Freq", "Lows - frequency", "LF Freq", 4.0f),
      button("classa81.lfPeak", "PK", "Lows: bell instead of shelf", "LF Peak", 0.0f, {2.0f, 4.0f}),
      button("classa81.eql", "EQL", "Bands and filters in the signal path (off: preamp and output stage only)", "EQL", 1.0f, {1.0f, 0.0f}),
      button("classa81.phase", "Ø", "Invert polarity", "Phase", 0.0f, {2.0f, 0.0f}),
  };
  m.controls[kLp].def = 1.0f;
  m.bands = {
      {.name = "Trim", .shape = Band::Shape::Level, .gain = kTrim, .fixedHz = 20.0},
      {.name = "HP", .shape = Band::Shape::LowCut, .freq = kHp},
      {.name = "LF", .shape = Band::Shape::LowShelf, .gain = kLfGain, .freq = kLfFreq, .alternate = kLfPeak},
      {.name = "LMF", .gain = kLmGain, .freq = kLmFreq},
      {.name = "HMF", .gain = kHmGain, .freq = kHmFreq},
      {.name = "HF", .shape = Band::Shape::HighShelf, .gain = kHfGain, .freq = kHfFreq, .alternate = kHfPeak},
      {.name = "LP", .shape = Band::Shape::HighCut, .freq = kLp},
  };

  m.panel = {Panel::Arrange::Grid, 4, 5};
  m.response = response;
  m.create = [](const KernelSetup& s) -> std::unique_ptr<Kernel> { return std::make_unique<ClassA81Kernel>(s); };
  return m;
}

}

const Model& classA81Model();
const Model& classA81Model() {
  static const Model model = describe();
  return model;
}

}
