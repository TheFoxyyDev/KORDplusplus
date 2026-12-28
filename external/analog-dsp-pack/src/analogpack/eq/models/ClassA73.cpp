#include "analogpack/core/Denormals.h"
#include "analogpack/eq/EqModel.h"
#include "analogpack/eq/parts/ClassAParts.h"
#include "analogpack/eq/parts/ClassAStage.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

namespace analogpack::channeleq {
namespace {
enum : int { kTrim, kHp, kHfGain, kMfGain, kMfFreq, kLfGain, kLfFreq, kEql, kPhase, kCount };

constexpr double kInputPrimaryOhm = 2 * 175.0 + 50.0, kInputSecondaryOhm = 2 * 56.0;
constexpr double kInputHenry = 40.0, kInputFluxLimit = 0.12;
constexpr double kLadder = 33.0 + 27.0 + 47.0 + 82.0 + 150.0 + 270.0 + 430.0;
constexpr double kLadderLoad = 1.0 / (1.0 / kLadder + 1.0 / 2200.0);
constexpr double kInputRatio = 0.25 * kLadderLoad / (kLadderLoad + kInputPrimaryOhm / 16.0 + kInputSecondaryOhm);

constexpr int kTrimSteps = 7, kTrimZero = 2;
constexpr std::array<double, kTrimSteps> kTap = {33.0, 60.0, 107.0, 189.0, 339.0, 609.0, 1039.0};
double tapGain(int step) { return kTap[static_cast<std::size_t>(step)] / kLadder; }

constexpr double kPreampGain = 7.791, kPreampLow = -6.7, kPreampHigh = 8.6;

constexpr double kOutputInputOhm = 56e3;
constexpr double kLoadOhm = 1.0 / (1.0 / 5100.0 + 1.0 / kOutputInputOhm);
constexpr double kBypassGain = kLoadOhm / (kLoadOhm + 2700.0);

constexpr double kFilterSourceOhm = 1200.0;
constexpr double kOpenLoadOhm = 1.0 / (1.0 / kLoadOhm + 1.0 / 39e3);
constexpr double kFilterOffGain = kOpenLoadOhm / (kOpenLoadOhm + kFilterSourceOhm);

constexpr double kOutputGain = 1.0 + 3300.0 * (1.0 / 1200.0 + 1.0 / 1500.0);
constexpr double kOutputPrimaryOhm = 12.0, kOutputSecondaryOhm = 40.0, kOutputRatio = 1.7, kLineOhm = 600.0;
constexpr double kReflectedOhm = (kLineOhm + kOutputSecondaryOhm) / (kOutputRatio * kOutputRatio) + kOutputPrimaryOhm;
constexpr double kCollectorOhm = 1.0 / (1.0 / kReflectedOhm + 1.0 / 3900.0);
constexpr double kOutputBias = 0.070;
constexpr double kOutputLow = -18.3;
constexpr double kOutputHenry = 1.0, kOutputFluxLimit = 0.23;
constexpr double kOutputFluxRest = kOutputHenry * kOutputBias;

constexpr double kAmpBias = 0.502e-3;

constexpr int kLfSteps = 5, kMfSteps = 7, kHpSteps = 5;
constexpr std::array<double, kLfSteps> kLfHz = {0.0, 35.0, 60.0, 110.0, 220.0};
constexpr std::array<double, kLfSteps> kLfFarad = {1e-12, 200e-9, 100e-9, 47e-9, 15e-9};
constexpr std::array<double, kMfSteps> kMfHz = {0.0, 360.0, 700.0, 1600.0, 3200.0, 4800.0, 7200.0};
constexpr std::array<double, kMfSteps> kMfFarad = {100e-9, 100e-9, 47e-9, 22e-9, 12.2e-9, 4.7e-9, 2.42e-9};

constexpr std::array<double, kMfSteps> kMfHenry = {1.954, 1.954, 1.100, 0.4498, 0.2126, 0.2126, 0.2126};
constexpr std::array<double, kHpSteps> kHpHz = {0.0, 50.0, 80.0, 160.0, 300.0};
constexpr std::array<double, kHpSteps> kHpFarad = {1e-6, 1e-6, 470e-9, 220e-9, 122e-9};
constexpr std::array<double, kHpSteps> kHpHenry = {10.0, 10.0, 7.0, 3.0, 1.3};

struct Spread {
  double treble = 1.0, bassIn = 1.0, bassOut = 1.0, midC = 1.0, midL = 1.0, cutC = 1.0, cutL = 1.0;
};

constexpr int kToneParts = 10, kMidParts = 6, kCutParts = 3;
using ToneNet = StateSpace<kToneParts, 3, 3>;
using MidNet = StateSpace<kMidParts, 3, 3>;
using CutNet = StateSpace<kCutParts, 1, 1>;

template <int K>
void amplifier(Nodal<K, 3, 3>& n, int input, int output, double feedbackFarad) {
  constexpr double kBeta = 450.0, kGm = kAmpBias / kThermalVolts;
  const int base = n.node(), emitter = n.node(), collector = n.node(), divider = n.node();
  n.c(input, base, 10e-6);
  n.r(input, kGnd, 100e3);
  n.gm(collector, emitter, base, kGm);
  n.r(base, emitter, kBeta / kGm);
  n.r(emitter, kGnd, 3300.0);
  n.c(emitter, kGnd, 100e-6);
  n.r(collector, kGnd, 1.0 / (1.0 / 27e3 + 1.0 / 180e3));
  n.c(collector, kGnd, n.warped(680e-12, 20e3));
  n.c(input, output, n.warped(feedbackFarad + 47e-12, 20e3));
  n.follower(collector, output, 5.5);
  n.r(output, divider, 3600.0);
  n.r(divider, kGnd, 820.0);
  n.r(base, divider, 39e3);
  n.inject(1, collector, emitter);
  n.inject(1, base, emitter, 1.0 / kBeta);
  n.inject(2, kGnd, collector);
  n.probe(0, collector);
  n.probe(1, base, emitter, kGm);
  n.probe(2, output);
}

void toneStage(double rate, double hf, double lf, double bassFarad, double shortOhm, const Spread& s, ToneNet& f) {
  Nodal<kToneParts, 3, 3> n(rate);
  const int sum = n.node(), out = n.node();
  amplifier(n, sum, out, 470e-12);

  const int left = n.node(), right = n.node(), wiper = n.node(), star = n.node();
  const auto half = [&](double part) { return 1.0 / (1.0 / (50e3 * part + 1.0) + 1.0 / shortOhm); };
  n.r(kIn, left, 6800.0);
  n.r(out, right, 6800.0);
  n.r(left, wiper, half(1.0 - lf));
  n.r(wiper, right, half(lf));
  n.c(left, star, bassFarad * s.bassIn);
  n.c(right, star, bassFarad * s.bassOut);
  n.r(star, kGnd, 12e3);
  n.c(wiper, star, 10e-9);
  n.r(wiper, sum, 12e3);

  const int a = n.node(), b = n.node(), slider = n.node();
  const double farad = n.warped(22e-9 * s.treble, 9e3);
  n.c(kIn, a, farad);
  n.r(a, slider, 620.0 + 10e3 * (1.0 - hf));
  n.r(slider, b, 620.0 + 10e3 * hf);
  n.c(b, out, farad);
  n.c(slider, sum, n.warped(15e-9 * s.treble, 14e3));
  n.build(f);
}

void midStage(double rate, double gain, double henry, double farad, double openOhm, const Spread& s, MidNet& f) {
  Nodal<kMidParts, 3, 3> n(rate);
  const int sum = n.node(), out = n.node();
  amplifier(n, sum, out, 180e-12);
  const int centre = n.node(), coil = n.node(), join = n.node(), wiper = n.node();
  n.r(kIn, centre, 6800.0);
  n.r(out, centre, 6800.0);
  n.r(centre, sum, 8200.0);

  n.r(sum, coil, 2700.0 + 65.0 * std::sqrt(henry) + openOhm);
  double l = henry * s.midL, c = farad * s.midC;
  const double centreHz = 1.0 / (2.0 * kClassAPi * std::sqrt(l * c));
  n.warpResonance(l, c, std::min(16e3, 2.0 * centreHz));
  n.l(coil, join, l);
  n.c(join, wiper, c);
  n.r(kIn, wiper, 10e3 * (1.0 - gain) + 1.0);
  n.r(wiper, out, 10e3 * gain + 1.0);
  n.build(f);
}

void cutStage(double rate, double henry, double farad, const Spread& s, CutNet& f) {
  Nodal<kCutParts, 1, 1> n(rate);
  const int a = n.node(), top = n.node(), coil = n.node(), out = n.node();
  n.r(kIn, a, kFilterSourceOhm);
  n.c(a, top, farad * s.cutC);
  n.r(top, coil, 80.0 * std::sqrt(henry));
  n.l(coil, kGnd, henry * s.cutL);
  n.c(top, out, farad * s.cutC);
  n.r(out, kGnd, kLoadOhm);
  n.probe(0, out);
  n.build(f);
}

constexpr double kTopHz = 40e3;

double coreCorner(double ohm, double henry) { return ohm / (2.0 * kClassAPi * henry); }
const double kInputCorner = coreCorner(kInputPrimaryOhm, kInputHenry);
double outputHenryAtRest() {
  return kOutputHenry / (1.0 + 5.0 * std::pow(kOutputFluxRest / kOutputFluxLimit, 4.0));
}
const double kOutputCorner = coreCorner(kOutputPrimaryOhm, outputHenryAtRest());

double unity();

double shortOhmOf(bool off) { return off ? 1.0 : 1e8; }
double openOhmOf(bool off) { return off ? 1e8 : 0.0; }

struct Curves {
  CurveGrid grid;
  std::vector<double> rest;
  StageCurve<kToneParts, 3> tone;
  StageCurve<kMidParts, 2> mid;
  StageCurve<kCutParts, 1> cut;
};

void setGrid(Curves& s, double sampleRate, int factor, const double* hz, int count) {
  if (!s.grid.same(sampleRate, factor)) s = {};
  const TopEnd top(sampleRate * factor, kTopHz);
  s.rest.resize(static_cast<std::size_t>(count));
  const bool changed = s.grid.set(sampleRate, factor, hz, count, [&](std::size_t i, double f, double phase) {
    const auto core = [f](double corner) { return 1.0 / (1.0 + corner * corner / (f * f)); };
    s.rest[i] = core(kInputCorner) * core(kOutputCorner) * top.power(phase);
  });
  if (!changed) return;
  s.tone.gridChanged();
  s.mid.gridChanged();
  s.cut.gridChanged();
}

void rawPower(const float* p, double sampleRate, int oversampling, const double* hz, int count, double* power) {
  if (count <= 0) return;
  static thread_local Curves s;
  setGrid(s, sampleRate, oversampling, hz, count);
  const double rate = sampleRate * oversampling, level = tapGain(stepOf(p[kTrim], kTrimSteps));
  const auto n = static_cast<std::size_t>(count);
  if (p[kEql] < 0.5f) {
    for (std::size_t i = 0; i < n; ++i) power[i] = s.rest[i] * level * level * kBypassGain * kBypassGain;
    return;
  }
  const auto unit = [](float v) { return static_cast<double>(std::clamp(v, 0.0f, 1.0f)); };
  const int lf = stepOf(p[kLfFreq], kLfSteps), mf = stepOf(p[kMfFreq], kMfSteps), hp = stepOf(p[kHp], kHpSteps);
  const auto li = static_cast<std::size_t>(lf), mi = static_cast<std::size_t>(mf), hi = static_cast<std::size_t>(hp);
  const std::vector<double>& tone =
      s.tone.get({p[kHfGain], p[kLfGain], static_cast<float>(lf)}, s.grid.re, s.grid.im, [&](PowerResponse<kToneParts>& r) {
        ToneNet f;
        toneStage(rate, unit(p[kHfGain]), unit(p[kLfGain]), kLfFarad[li], shortOhmOf(lf == 0), {}, f);
        r.set(f, 2);
      });
  const std::vector<double>& mid =
      s.mid.get({p[kMfGain], static_cast<float>(mf)}, s.grid.re, s.grid.im, [&](PowerResponse<kMidParts>& r) {
        MidNet f;
        midStage(rate, unit(p[kMfGain]), kMfHenry[mi], kMfFarad[mi], openOhmOf(mf == 0), {}, f);
        r.set(f, 2);
      });
  for (std::size_t i = 0; i < n; ++i) power[i] = s.rest[i] * level * level * tone[i] * mid[i];
  if (hp == 0) {
    for (std::size_t i = 0; i < n; ++i) power[i] *= kFilterOffGain * kFilterOffGain;
    return;
  }
  const std::vector<double>& cut =
      s.cut.get({static_cast<float>(hp)}, s.grid.re, s.grid.im, [&](PowerResponse<kCutParts>& r) {
        CutNet f;
        cutStage(rate, kHpHenry[hi], kHpFarad[hi], {}, f);
        r.set(f, 0);
      });
  for (std::size_t i = 0; i < n; ++i) power[i] *= cut[i];
}

constexpr std::array<float, kCount> kNeutral = {stepPosition(kTrimZero, kTrimSteps), 0.0f, 0.5f, 0.5f, 0.0f, 0.5f, 0.0f, 1.0f, 0.0f};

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
  rawPower(p, setup.sampleRate, innerFactor(setup.oversampling), hz, count, db);
  const double scale = unity() * unity();
  for (int i = 0; i < count; ++i) db[i] = 10.0 * std::log10(db[i] * scale + 1e-24);
}

class ClassA73Kernel final : public Kernel {
public:
  explicit ClassA73Kernel(const KernelSetup& s) : sampleRate_(s.sampleRate) {
    oversampler_.prepare(innerFactor(s.oversampling), s.sampleRate);
    rate_ = s.sampleRate * oversampler_.factor();
    if (s.tolerances) {
      std::uint32_t seed = s.seed * 2654435761u + 73u;
      const auto draw = [&seed] {
        seed = seed * 1664525u + 1013904223u;
        return 1.0 + 0.05 * (static_cast<double>(seed >> 8) / 8388608.0 - 1.0);
      };
      for (double* v : {&spread_.treble, &spread_.bassIn, &spread_.bassOut, &spread_.midC, &spread_.midL, &spread_.cutC, &spread_.cutL})
        *v = draw();
    }
    const TopEnd top(rate_, kTopHz);
    topB_ = both(top.b0);
    topA1_ = both(top.a1);
    topA2_ = both(top.a2);
    tone_.bias = mid_.bias = kAmpBias;
    tone_.limits = mid_.limits = SoftLimits(-8.2, 8.3, 0.25);

    outScale_ = unity() / (kInputRatio * kPreampGain * kOutputGain);
    reset();
  }

  int latencyFrames() const override { return oversampler_.latencyFrames(); }

  void reset() override {
    oversampler_.reset();
    tone_.reset();
    mid_.reset();
    for (D2& x : cutState_) x = D2{};
    inputFlux_ = inputBefore_ = outputFlux_ = outputBefore_ = top1_ = top2_ = D2{};

    const double share = kOutputFluxRest * (1.0 / kOutputFluxLimit), square = share * share;
    resting_ = kOutputFluxRest * (1.0 + square * square) * (1.0 / kOutputHenry) == restCurrent_;
    moving_ = fresh_ = true;
    until_ = 0;
    overload_ = false;
  }

  void set(int control, float position) override {
    auto& goal = target_[static_cast<std::size_t>(control)];
    if (goal != position) moving_ = true;
    goal = position;
  }

  void process(const float* const* in, float* const* out, int channels, int frames) override {
    ScopedNoDenormals guard;
    peak_ = D2{};
    const float* left = in[0];
    const float* right = in[channels > 1 ? 1 : 0];
    for (int i = 0; i < frames; ++i) {
      if (--until_ < 0) {
        until_ = kControlFrames - 1;
        if (moving_) control();
      }
      const D2 x = D2{static_cast<double>(left[i]), static_cast<double>(right[i])} * kClassAVolts;
      if (resting_ && x[0] == 0.0 && x[1] == 0.0) {
        out[0][i] = 0.0f;
        if (channels > 1) out[1][i] = 0.0f;
        continue;
      }
      resting_ = false;
      const D2 y = oversampler_.tick(x, [this](D2 v) { return tick(v); });
      out[0][i] = static_cast<float>(y[0]);
      if (channels > 1) out[1][i] = static_cast<float>(y[1]);
    }
    overload_ = std::max(peak_[0], peak_[1]) > 0.9 * kOutputBias * kCollectorOhm;
  }

  bool overload() const override { return overload_; }

private:
  static constexpr int kControlFrames = 16;

  void control() {
    const auto at = [this](int c) { return static_cast<double>(target_[static_cast<std::size_t>(c)]); };
    const auto step = [this](int c, int steps) {
      return static_cast<std::size_t>(stepOf(target_[static_cast<std::size_t>(c)], steps));
    };
    const double slow = slow_, fast = fast_;
    const bool jump = fresh_;
    fresh_ = false;

    moving_ = trim_.to(tapGain(static_cast<int>(step(kTrim, kTrimSteps))), slow, jump);
    moving_ |= phase_.to(at(kPhase) >= 0.5 ? -1.0 : 1.0, fast, jump);
    const bool wasOut = eql_.now <= 0.0;
    moving_ |= eql_.to(at(kEql) >= 0.5 ? 1.0 : 0.0, fast, jump);
    if (wasOut && eql_.now > 0.0 && !jump) {
      tone_.reset();
      mid_.reset();
      for (D2& x : cutState_) x = D2{};
    }

    const std::size_t lf = step(kLfFreq, kLfSteps), mf = step(kMfFreq, kMfSteps), hp = step(kHp, kHpSteps);
    bool tone = hf_.to(at(kHfGain), slow, jump);
    tone |= lf_.to(at(kLfGain), slow, jump);
    tone |= lfFarad_.to(std::log(kLfFarad[lf]), slow, jump);
    tone |= lfShort_.to(std::log(shortOhmOf(lf == 0)), slow, jump);
    if (tone || jump)
      toneStage(rate_, hf_.now, lf_.now, std::exp(lfFarad_.now), std::exp(lfShort_.now), spread_, tone_.net);

    const double open = mf == 0 ? std::log(1e8) : 0.0;
    const bool wasOpen = mfOpen_.now >= std::log(1e7);
    bool mid = mf_.to(at(kMfGain), slow, jump);
    if (mf > 0) {
      mid |= mfFarad_.to(std::log(kMfFarad[mf]), slow, jump || wasOpen);
      mid |= mfHenry_.to(std::log(kMfHenry[mf]), slow, jump || wasOpen);
    } else if (jump) {
      mfFarad_.now = std::log(kMfFarad[0]);
      mfHenry_.now = std::log(kMfHenry[0]);
    }
    mid |= mfOpen_.to(open, slow, jump);
    if (mid || jump)
      midStage(rate_, mf_.now, std::exp(mfHenry_.now), std::exp(mfFarad_.now), std::exp(mfOpen_.now) - 1.0, spread_, mid_.net);

    const bool wasOff = cutMix_.now <= 0.0;
    bool cut = false;
    if (hp > 0) {
      cut |= hpFarad_.to(std::log(kHpFarad[hp]), slow, jump || wasOff);
      cut |= hpHenry_.to(std::log(kHpHenry[hp]), slow, jump || wasOff);
      if (wasOff && !jump)
        for (D2& x : cutState_) x = D2{};
    }
    moving_ |= tone || mid || cut;
    moving_ |= cutMix_.to(hp > 0 ? 1.0 : 0.0, fast, jump);
    if (cut) cutStage(rate_, std::exp(hpHenry_.now), std::exp(hpFarad_.now), spread_, cutNet_);
  }

  D2 tick(D2 v) {
    const double dt = 1.0 / rate_;

    const D2 flux = inputFlux_ * (1.0 / kInputFluxLimit);
    v -= inputFlux_ * (1.0 + flux * flux) * (kInputPrimaryOhm / kInputHenry);
    inputFlux_ += 0.5 * dt * (v + inputBefore_);
    inputBefore_ = v;

    v = preampLimits_(v * (kInputRatio * kPreampGain * trim_.now));

    D2 y = v * kBypassGain;
    if (eql_.now > 0.0) {
      D2 e = mid_.tick(tone_.tick(v));
      D2 filtered = e * kFilterOffGain;
      if (cutMix_.now > 0.0) filtered += cutMix_.now * (cut(e) - filtered);
      y += eql_.now * (filtered - y);
    }

    const D2 total = outputFlux_ + kOutputFluxRest, share = total * (1.0 / kOutputFluxLimit), share2 = share * share;
    const D2 current = total * (1.0 + share2 * share2) * (1.0 / kOutputHenry) - restCurrent_;
    v = y * kOutputGain;
    peak_ = vmax(peak_, vabs(v));
    v = outputLimits_.withTop(v, vmax((kOutputBias - current) * kCollectorOhm, both(1.0)));
    v -= current * kOutputPrimaryOhm;
    outputFlux_ += 0.5 * dt * (v + outputBefore_);
    outputBefore_ = v;

    v *= outScale_ * phase_.now / kClassAVolts;
    const D2 o = topB_ * v + top1_;
    top1_ = 2.0 * topB_ * v - topA1_ * o + top2_;
    top2_ = topB_ * v - topA2_ * o;
    return o;
  }

  D2 cut(D2 in) {
    const D2 a = cutState_[0], b = cutState_[1], c = cutState_[2];
    const CutNet& f = cutNet_;
    cutState_[0] = f.a[0][0] * a + f.a[0][1] * b + f.a[0][2] * c + f.b[0][0] * in;
    cutState_[1] = f.a[1][0] * a + f.a[1][1] * b + f.a[1][2] * c + f.b[1][0] * in;
    cutState_[2] = f.a[2][0] * a + f.a[2][1] * b + f.a[2][2] * c + f.b[2][0] * in;
    return f.c[0][0] * a + f.c[0][1] * b + f.c[0][2] * c + f.d[0][0] * in;
  }

  double sampleRate_, rate_ = 192000.0, outScale_ = 1.0;
  const double slow_ = 1.0 - std::exp(-kControlFrames / (0.012 * sampleRate_));
  const double fast_ = 1.0 - std::exp(-kControlFrames / (0.004 * sampleRate_));
  bool moving_ = true, resting_ = true;
  double restCurrent_ = kOutputFluxRest * (1.0 + std::pow(kOutputFluxRest / kOutputFluxLimit, 4.0)) / kOutputHenry;
  Spread spread_;
  StereoOversampler oversampler_;
  ClassAStage<kToneParts> tone_;
  ClassAStage<kMidParts> mid_;
  CutNet cutNet_;
  D2 cutState_[kCutParts] = {};
  SoftLimits preampLimits_{kPreampLow, kPreampHigh, 0.25};
  SoftLimits outputLimits_{kOutputLow, kOutputBias * kCollectorOhm, 0.4};
  D2 inputFlux_{}, inputBefore_{}, outputFlux_{}, outputBefore_{}, top1_{}, top2_{}, topB_{}, topA1_{}, topA2_{}, peak_{};
  std::array<float, kCount> target_ = kNeutral;
  Glide trim_, phase_, eql_, hf_, lf_, lfFarad_, lfShort_, mf_, mfFarad_, mfHenry_, mfOpen_, hpFarad_, hpHenry_, cutMix_;
  int until_ = 0;
  bool fresh_ = true, overload_ = false;
};

GainScale gainScale(int gain, int freq, int step, int steps, double hz) {
  std::array<float, kCount> p = kNeutral;
  if (freq >= 0) p[static_cast<std::size_t>(freq)] = stepPosition(step, steps);
  return GainScale([&p, gain, hz](float position) {
    p[static_cast<std::size_t>(gain)] = position;
    double power = 1.0;
    rawPower(p.data(), 48000.0, 8, &hz, 1, &power);
    return 10.0 * std::log10(power);
  });
}

double hfDb(double p) {
  static const GainScale scale = gainScale(kHfGain, -1, 0, 0, 12e3);
  return scale.at(p);
}
double mfDb(double p) {
  static const GainScale scale = gainScale(kMfGain, kMfFreq, 3, kMfSteps, 1600.0);
  return scale.at(p);
}
double lfDb(double p) {
  static const GainScale scale = gainScale(kLfGain, kLfFreq, 2, kLfSteps, 35.0);
  return scale.at(p);
}
double trimDb(double p) {
  return 20.0 * std::log10(tapGain(stepOf(static_cast<float>(p), kTrimSteps)) / tapGain(kTrimZero));
}
std::string trimText(double p) { return stepDbText((stepOf(static_cast<float>(p), kTrimSteps) - kTrimZero) * 5); }

Model describe() {
  Model m;
  m.id = "classa73";
  m.name = "Class A 73";
  m.shortName = "A73";
  m.about = "1970s transistor module: transformers, highs, stepped mids with inductor, lows, high-pass";
  m.controls = {
      {.id = "classa73.trim", .name = "Trim", .longName = "Trim (preamp, 5 dB steps)", .laneName = "Trim",
       .value = trimDb, .def = kNeutral[kTrim], .steps = kTrimSteps, .place = {0.0f, 0.0f}, .text = trimText},
      {.id = "classa73.hpFreq", .name = "HP", .longName = "High-pass, 18 dB/octave", .laneName = "HP",
       .unit = Unit::Hz, .value = [](double p) { return stepped(kHpHz, p); }, .def = 0.0f, .steps = kHpSteps,
       .place = {1.0f, 0.0f}, .text = [](double p) { return stepHzText(stepped(kHpHz, p)); }},
      {.id = "classa73.hfGain", .name = "HF", .longName = "Highs (shelf, 12 kHz)", .laneName = "HF",
       .value = hfDb, .centered = true, .place = {0.0f, 1.0f}},
      {.id = "classa73.mfGain", .name = "MF", .longName = "Mids (active once a frequency is selected)",
       .laneName = "MF", .value = mfDb, .centered = true, .place = {0.0f, 2.0f}},
      {.id = "classa73.mfFreq", .name = "Freq", .longName = "Mid band - frequency", .laneName = "MF Freq",
       .unit = Unit::Hz, .value = [](double p) { return stepped(kMfHz, p); }, .def = 0.0f, .steps = kMfSteps,
       .place = {1.0f, 2.0f}, .text = [](double p) { return stepHzText(stepped(kMfHz, p)); }},
      {.id = "classa73.lfGain", .name = "LF",
       .longName = "Lows (shelf; active once a frequency is selected)", .laneName = "LF", .value = lfDb,
       .centered = true, .place = {0.0f, 3.0f}},
      {.id = "classa73.lfFreq", .name = "Freq", .longName = "Lows - frequency", .laneName = "LF Freq",
       .unit = Unit::Hz, .value = [](double p) { return stepped(kLfHz, p); }, .def = 0.0f, .steps = kLfSteps,
       .place = {1.0f, 3.0f}, .text = [](double p) { return stepHzText(stepped(kLfHz, p)); }},
      {.id = "classa73.eql", .name = "EQL", .longName = "Bands and high-pass in the signal path (off: preamp and output stage only)",
       .laneName = "EQL", .unit = Unit::None, .def = 1.0f, .isSwitch = true, .place = {0.0f, 4.0f}},
      {.id = "classa73.phase", .name = "PHASE", .longName = "Invert polarity", .laneName = "Phase",
       .unit = Unit::None, .def = 0.0f, .isSwitch = true, .place = {1.0f, 4.0f}},
  };
  m.bands = {
      {.name = "Trim", .shape = Band::Shape::Level, .gain = kTrim, .fixedHz = 20.0},
      {.name = "HP", .shape = Band::Shape::LowCut, .freq = kHp},
      {.name = "LF", .shape = Band::Shape::LowShelf, .gain = kLfGain, .freq = kLfFreq},
      {.name = "MF", .gain = kMfGain, .freq = kMfFreq},
      {.name = "HF", .shape = Band::Shape::HighShelf, .gain = kHfGain, .fixedHz = 12000.0},
  };
  m.panel = {Panel::Arrange::Grid, 2, 5};
  m.neutralDb = 1.2;
  m.response = response;
  m.create = [](const KernelSetup& s) -> std::unique_ptr<Kernel> { return std::make_unique<ClassA73Kernel>(s); };
  return m;
}

}

const Model& classA73Model();
const Model& classA73Model() {
  static const Model model = describe();
  return model;
}

}
