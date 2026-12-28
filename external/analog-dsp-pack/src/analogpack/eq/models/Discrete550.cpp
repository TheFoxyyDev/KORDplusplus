#include "analogpack/eq/EqModel.h"
#include "analogpack/eq/parts/NetFilter.h"
#include "analogpack/eq/parts/OpAmp.h"
#include "analogpack/eq/parts/Stereo2.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <memory>
#include <unordered_map>

namespace analogpack::channeleq {
namespace {
enum : int { kTrim, kHfGain, kHfFreq, kHfShelf, kMfGain, kMfFreq, kLfGain, kLfFreq, kLfShelf, kFilter, kCount };

constexpr int kGainSteps = 11, kFreqSteps = 5, kTrimSteps = 15;
constexpr std::array<double, 6> kGainDb = {0.0, 2.0, 4.0, 6.0, 9.0, 12.0};
constexpr std::array<double, kFreqSteps> kLfHz = {50.0, 100.0, 200.0, 300.0, 400.0};
constexpr std::array<double, kFreqSteps> kMfHz = {400.0, 800.0, 1500.0, 3000.0, 5000.0};
constexpr std::array<double, kFreqSteps> kHfHz = {5000.0, 7000.0, 10000.0, 12500.0, 15000.0};

struct Strap {
  int resistor;
  bool lowIn, lowOut;
};
constexpr std::array<double, 7> kTrimOhm = {1e9, 510.0, 180.0, 91.0, 39.0, 10.0, 0.0};
constexpr std::array<Strap, kTrimSteps> kStraps = {{
    {0, false, true},  {1, false, true},  {2, false, true},  {3, false, true},  {0, false, false},
    {1, false, false}, {2, false, false}, {3, false, false}, {4, false, false}, {5, false, false},
    {6, false, false}, {3, true, false},  {4, true, false},  {5, true, false},  {6, true, false}}};
constexpr int kTrimUnity = 4;

int detent(float position, int steps) {
  return static_cast<int>(std::lround(std::clamp(position, 0.0f, 1.0f) * static_cast<float>(steps - 1)));
}

struct Setting {
  int trim = kTrimUnity;
  int hf = 0, hfFreq = 0, mf = 0, mfFreq = 0, lf = 0, lfFreq = 0;
  bool hfShelf = false, lfShelf = false, filter = false;

  void set(int control, float p) {
    switch (control) {
      case kTrim: trim = detent(p, kTrimSteps); break;
      case kHfGain: hf = detent(p, kGainSteps) - 5; break;
      case kHfFreq: hfFreq = detent(p, kFreqSteps); break;
      case kHfShelf: hfShelf = p >= 0.5f; break;
      case kMfGain: mf = detent(p, kGainSteps) - 5; break;
      case kMfFreq: mfFreq = detent(p, kFreqSteps); break;
      case kLfGain: lf = detent(p, kGainSteps) - 5; break;
      case kLfFreq: lfFreq = detent(p, kFreqSteps); break;
      case kLfShelf: lfShelf = p >= 0.5f; break;
      case kFilter: filter = p >= 0.5f; break;
      default: break;
    }
  }
};

constexpr double kLadder = 23180.0;

constexpr std::array<double, 5> kBridge = {6980.0, 10460.0, 13780.0, 18310.0, 23180.0};
constexpr std::array<double, 5> kFoot = {13510.0, 8980.0, 6880.0, 5100.0, 3920.0};
constexpr std::array<double, 5> kHfShelfFoot = {26640.0, 18580.0, 13220.0, 9390.0, 6650.0};
constexpr std::array<double, 5> kLfShelfFoot = {26540.0, 17230.0, 12810.0, 8890.0, 6340.0};

constexpr std::array<double, kFreqSteps> kHfCap = {3.34e-9, 2.34e-9, 1.66e-9, 1.33e-9, 1.0e-9};
constexpr std::array<double, kFreqSteps> kHfShelfCap = {6.65e-9, 4.85e-9, 3.35e-9, 2.67e-9, 2.2e-9};
constexpr std::array<double, kFreqSteps> kMfCap = {43.1e-9, 21.1e-9, 11.1e-9, 5.5e-9, 3.3e-9};
constexpr std::array<double, kFreqSteps> kLfCap = {313e-9, 163e-9, 81e-9, 54e-9, 39e-9};
constexpr std::array<double, kFreqSteps> kLfShelfCap = {90.5e-9, 43.5e-9, 21.5e-9, 14.7e-9, 10e-9};

constexpr double kBufferOhm = 6.5;
constexpr double kBufferFarad = 39e-12;
constexpr double kBias = 2.2e6;
constexpr double kStopper = 1000.0;
constexpr double kReturnCap = 250e-6;

enum Part : int { kHfCut, kHfBoost, kFilterLow, kFilterHigh, kMfCut, kMfBoost, kLfCut, kLfBoost, kParts,
                  kRest = kParts, kSections };

enum class Shape { Bell, HighShelf, LowShelf };

struct Circuit {
  Net n;
  int out = 0;
  bool main = false;
  explicit Circuit(bool mainOnly) : main(mainOnly) {}

  void small(int a, int b, double farad) {
    if (!main) n.c(a, b, farad);
  }
  int bufferOutput() {
    if (main) return Net::kSource;
    const int node = n.node();
    n.r(Net::kSource, node, kBufferOhm);
    return node;
  }
  int input(int from, double farad = kBufferFarad) {
    const int in = n.node();
    n.r(from, in, kStopper);
    n.r(in, Net::kGround, kBias);
    small(in, Net::kGround, farad);
    return in;
  }

  int ladder(int from, int step, Shape shape, double cap, double shelfCap) {
    const int end = n.node();
    if (step == 0) {
      n.r(from, end, kLadder);
      return end;
    }
    const auto k = static_cast<std::size_t>(step - 1);
    int tap = end;
    if (step < 5) {
      tap = n.node();
      n.r(tap, end, kLadder - kBridge[k]);
    }
    n.r(from, tap, kBridge[k]);
    int ground = Net::kGround;
    if (highBand && !main) {
      ground = n.node();
      n.c(ground, Net::kGround, kReturnCap);
    }
    if (shape == Shape::Bell || !main) {
      const int joint = n.node();
      n.c(from, joint, cap);
      n.r(joint, ground, kFoot[k]);
      if (shape == Shape::Bell) n.c(joint, tap, cap);
    }
    if (shape == Shape::HighShelf) {
      const int foot = n.node();
      n.c(tap, foot, shelfCap);
      n.r(foot, ground, kHfShelfFoot[k]);
    } else if (shape == Shape::LowShelf) {
      const int foot = n.node();
      n.c(from, tap, shelfCap);
      n.r(tap, foot, kLfShelfFoot[k]);
      n.c(foot, Net::kGround, 12.5e-6);
    }
    return end;
  }
  bool highBand = false;
};

double trimShunt(int trim) {
  return 56.0 + kTrimOhm[static_cast<std::size_t>(kStraps[static_cast<std::size_t>(trim)].resistor)];
}

int stepOf(int part, const Setting& s) {
  switch (part) {
    case kHfCut: return std::max(0, -s.hf);
    case kHfBoost: return std::max(0, s.hf);
    case kMfCut: return std::max(0, -s.mf);
    case kMfBoost: return std::max(0, s.mf);
    case kLfCut: return std::max(0, -s.lf);
    case kLfBoost: return std::max(0, s.lf);
    default: return 0;
  }
}

Circuit circuitOf(int part, const Setting& s, bool main, bool withC61 = false) {
  Circuit c(main);
  Net& n = c.n;
  const int step = stepOf(part, s);
  const double shunt = trimShunt(s.trim);
  const auto hf = static_cast<std::size_t>(s.hfFreq), mf = static_cast<std::size_t>(s.mfFreq),
             lf = static_cast<std::size_t>(s.lfFreq);
  switch (part) {
    case kHfCut:
    case kHfBoost: {
      c.highBand = true;
      const int from = part == kHfBoost ? static_cast<int>(Net::kSource) : c.bufferOutput();
      const int end = c.ladder(from, step, s.hfShelf ? Shape::HighShelf : Shape::Bell, kHfCap[hf], kHfShelfCap[hf]);
      if (part == kHfCut) {
        c.out = c.input(end);
        break;
      }
      c.out = n.node();
      n.r(end, c.out, kStopper);
      n.r(c.out, Net::kSource, kBias);
      c.small(c.out, Net::kSource, 10e-12);
      break;
    }
    case kMfCut:
    case kMfBoost: {
      int from = 0;
      if (part == kMfCut) {
        from = c.bufferOutput();
      } else {
        from = n.node();
        n.r(Net::kSource, from, 200.0);
        n.r(from, Net::kGround, shunt);
        c.small(Net::kSource, from, 4.7e-9);
      }
      const int end = c.ladder(from, step, Shape::Bell, kMfCap[mf], 0.0);
      n.c(from, end, 47e-12);
      c.out = c.input(end);
      break;
    }
    case kLfCut:
    case kLfBoost: {
      const int from = c.bufferOutput();
      const int end = c.ladder(from, step, s.lfShelf ? Shape::LowShelf : Shape::Bell, kLfCap[lf], kLfShelfCap[lf]);
      if (part == kLfCut) {
        c.out = c.input(end, 47e-12);
        break;
      }

      n.source2 = 1.0 + 200.0 / shunt;
      c.small(from, end, 47e-12);
      c.out = n.node();
      n.r(end, c.out, kStopper);
      n.r(c.out, Net::kSource2, kBias);
      if (withC61 || !main) n.c(c.out, Net::kSource2, 22e-12);
      break;
    }
    default: {
      const int a = n.node(), b = n.node(), d = n.node(), e = n.node(), foot = n.node();
      n.c(Net::kSource, a, 6.4e-6);
      n.r(a, foot, 680.0);
      n.c(a, b, 0.64e-6);
      n.r(b, foot, 6800.0);
      n.r(b, d, 560.0);
      n.c(d, foot, 0.01e-6);
      n.r(d, e, 5600.0);
      n.c(e, foot, 0.001e-6);
      n.r(foot, Net::kGround, 100e3);
      if (s.filter) n.c(foot, Net::kGround, kReturnCap);
      c.out = c.input(e);
      break;
    }
  }
  return c;
}

int keyOf(int part, const Setting& s) {
  const auto band = [](int step, int freq, bool shelf) {
    return step == 0 ? 0 : (step * 5 + freq) * 2 + (shelf ? 1 : 0);
  };
  const int resistor = kStraps[static_cast<std::size_t>(s.trim)].resistor;
  switch (part) {
    case kHfCut: return band(std::max(0, -s.hf), s.hfFreq, s.hfShelf);
    case kHfBoost: return band(std::max(0, s.hf), s.hfFreq, s.hfShelf);
    case kMfCut: return band(std::max(0, -s.mf), s.mfFreq, false);
    case kMfBoost:
      return band(std::max(0, s.mf), s.mfFreq, false) +
             64 * (resistor + 7 * band(std::max(0, s.lf), s.lfFreq, s.lfShelf));
    case kLfCut: return band(std::max(0, -s.lf), s.lfFreq, s.lfShelf);
    case kLfBoost: return band(std::max(0, s.lf), s.lfFreq, s.lfShelf) + 64 * resistor;
    default: return s.filter ? 1 : 0;
  }
}

struct MidBoost {
  Circuit mid, low;
  Cx level;
  MidBoost(const Setting& s, bool main)
      : mid(circuitOf(kMfBoost, s, main)), low(circuitOf(kLfBoost, s, main, true)), level(low.n.source2) {}

  Cx operator()(double hz) const {
    const Cx m = mid.n.solve(hz, mid.out), both = low.n.solve(hz, low.out);
    Net direct = low.n;
    direct.source2 = 0.0;
    const Cx path = direct.solve(hz, low.out), back = (both - path) / level;
    return (m * path + back) / both;
  }
};

constexpr int kRestPoints = 17, kRestAudible = 15;
double restHz(int i) {
  return 20000.0 * std::pow(200.0, static_cast<double>(i - kRestAudible + 1) / (kRestAudible - 1));
}

struct Design {
  Section section;
  std::array<Cx, kRestPoints> rest;
};

Design design(int part, const Setting& s, double rate) {
  const bool midBoost = part == kMfBoost;
  const Circuit main = circuitOf(part, s, true);
  const auto exact = [&, mid = MidBoost(s, true)](double hz) {
    return midBoost ? mid(hz) : main.n.solve(hz, main.out);
  };
  const auto digital = [rate](const Section& f, double hz) { return f.at(std::polar(1.0, -2.0 * kPiD * hz / rate)); };
  Design d;
  Section other;
  if (part == kFilterLow || part == kFilterHigh) {
    Section low, high;
    for (int pass = 0; pass < 4; ++pass) {
      low = fit([&](double hz) { return exact(hz) / digital(high, hz); }, rate, s.filter ? 50.0 : 3.0, 2, 2.0, 2000.0);
      high = fit([&](double hz) { return exact(hz) / digital(low, hz); }, rate, 15000.0, s.filter ? 2 : 1, 300.0);
    }
    d.section = part == kFilterLow ? low : high;
    other = low;
  } else {
    double centre = 1000.0;
    if (part == kHfCut || part == kHfBoost) centre = s.hfShelf ? 5000.0 : kHfHz[static_cast<std::size_t>(s.hfFreq)];
    if (part == kMfCut || part == kMfBoost) centre = kMfHz[static_cast<std::size_t>(s.mfFreq)];
    if (part == kLfCut || part == kLfBoost)
      centre = kLfHz[static_cast<std::size_t>(s.lfFreq)] * (s.lfShelf ? 3.0 : 1.0);

    const bool hfShelf = (part == kHfCut || part == kHfBoost) && s.hfShelf;
    const bool lfShelf = (part == kLfCut || part == kLfBoost) && s.lfShelf;
    if (stepOf(part, s) > 0) d.section = fit(exact, rate, centre, hfShelf ? 1 : 2, lfShelf ? 0.05 : 4.0);
    else d.section.b0 = std::real(exact(1000.0));
  }
  d.rest.fill(1.0);
  if (part == kFilterLow) return d;
  const Circuit full = circuitOf(part, s, false);
  const MidBoost fullMid(s, false);
  for (int i = 0; i < kRestPoints; ++i) {
    const double hz = restHz(i);
    d.rest[static_cast<std::size_t>(i)] =
        (midBoost ? fullMid(hz) : full.n.solve(hz, full.out)) / (digital(d.section, hz) * digital(other, hz));
  }
  return d;
}

template <typename Designs>
Section restOf(const Designs& designs, double rate) {
  std::array<Cx, kRestPoints> total;
  total.fill(1.0);
  for (int p = 0; p < kParts; ++p) {
    const bool feedback = p == kHfBoost || p == kMfBoost || p == kLfBoost;
    const auto& rest = designs(p).rest;
    for (std::size_t i = 0; i < total.size(); ++i) total[i] = feedback ? total[i] / rest[i] : total[i] * rest[i];
  }
  const auto wanted = [&total](int i) { return total[static_cast<std::size_t>(i)]; };

  Section best;
  double least = 1e9;
  for (int order = 1; order <= 2; ++order)
    for (int points = kRestAudible; points <= kRestPoints; ++points) {
      const Section f = fitPoints<kRestPoints>(wanted, restHz, rate, 20000.0, order, points);
      double worst = 0.0;
      for (int i = 0; i < kRestAudible; ++i) {
        const double ratio = std::norm(f.at(std::polar(1.0, -2.0 * kPiD * restHz(i) / rate))) / std::norm(wanted(i));
        worst = std::max(worst, std::fabs(ratio - 1.0));
      }
      if (worst < least) {
        least = worst;
        best = f;
      }
    }
  return best;
}

constexpr double kVolts = 8.69;
constexpr double kInputDivider = 7500.0 / (7500.0 + 11000.0);

constexpr double kCopper = 85.0 / 9.0;
constexpr double kInductance = 1.0;
constexpr double kFluxKnee = 0.0703;
constexpr double kCouplingFarad = 470e-6, kCouplingOhm = 47.0;

double turns(int trim) { return kStraps[static_cast<std::size_t>(trim)].lowOut ? 1.0 : 3.0; }
double loadSiemens(int trim) { return turns(trim) * turns(trim) / 600.0; }
double inputGain(int trim) { return kStraps[static_cast<std::size_t>(trim)].lowIn ? 1.0 : kInputDivider; }

Cx transformer(int trim, double hz) {
  const Cx s(0.0, 2.0 * kPiD * hz);
  const Cx load = 1.0 / (loadSiemens(trim) + 1.0 / (s * kInductance));
  return load / (load + kCopper + 1.0 / (1.0 / kCouplingOhm + s * kCouplingFarad));
}

constexpr double kThermal = 0.0259, kBufferSpan = 11.4, kBufferDrop = 0.00055;
constexpr double kBufferGain = 1.0 - kBufferDrop - kThermal / kBufferSpan;

constexpr parts::OpAmp kAmp = parts::opamp2520();
constexpr double kSlew = kAmp.slew;
constexpr double kSlewError = kSlew / (2.0 * kPiD * kAmp.unityHz);
constexpr double kRail1 = 12.4, kRail2 = 11.5, kKnee = 0.6;

double makeup();

template <typename Sections>
double chainGain(const Sections& section, int trim, double hz, double rate) {
  const Cx z = std::polar(1.0, -2.0 * kPiD * hz / rate);
  const auto at = [&](int part) { return std::norm(section(part).at(z)); };
  const double forward = at(kRest) * at(kFilterLow) * at(kFilterHigh) * at(kHfCut) * at(kMfCut) * at(kLfCut);
  const double feedback = at(kHfBoost) * at(kMfBoost) * at(kLfBoost);
  return std::sqrt(forward / feedback) * kBufferGain * kBufferGain * std::abs(transformer(trim, hz)) * turns(trim) *
         inputGain(trim);
}

double makeup() {
  static const double value = [] {
    const Setting rest;
    std::array<Design, kParts> d;
    for (int p = 0; p < kParts; ++p) d[static_cast<std::size_t>(p)] = design(p, rest, 192000.0);
    std::array<Section, kSections> s;
    for (std::size_t p = 0; p < kParts; ++p) s[p] = d[p].section;
    s[kRest] = restOf([&d](int p) -> const Design& { return d[static_cast<std::size_t>(p)]; }, 192000.0);
    return 1.0 / chainGain([&s](int p) { return s[static_cast<std::size_t>(p)]; }, kTrimUnity, 1000.0, 192000.0);
  }();
  return value;
}

int factorFor(double sampleRate, int oversampling) {
  return std::max(1, (oversampling <= 2 ? 2 : oversampling >= 8 ? 8 : 4) / (sampleRate >= 80000.0 ? 2 : 1));
}

class Discrete550Kernel final : public Kernel {
public:
  explicit Discrete550Kernel(const KernelSetup& s) : makeup_(makeup()) {
    const int factor = factorFor(s.sampleRate, s.oversampling);
    rate_ = s.sampleRate * factor;
    oversampler_.prepare(factor, s.sampleRate);
    maxStep_ = both(kSlew / rate_);
    perStep_ = both(rate_ / kSlew);
    dt_ = both(1.0 / rate_);
    dtPerFarad_ = both(1.0 / (rate_ * kCouplingFarad));
    rampFrames_ = std::max(1, static_cast<int>(0.020 * s.sampleRate));
    keys_.fill(-1);
    for (const bool in : {false, true}) {
      Setting filter;
      filter.filter = in;
      for (const int p : {kFilterLow, kFilterHigh})
        filters_[in ? 1 : 0][p == kFilterLow ? 0 : 1] = design(p, filter, rate_);
    }
    retarget();
    now_ = target_;
  }

  int latencyFrames() const override { return oversampler_.latencyFrames(); }

  void reset() override {
    oversampler_.reset();
    state_ = {};
    amp1_ = amp2_ = bend_ = coupling_ = flux_ = D2{};
    if (dirty_) retarget();
    now_ = target_;
    ramp_ = 0;
  }

  void set(int control, float position) override {
    setting_.set(control, position);
    dirty_ = true;
  }

  void process(const float* const* in, float* const* out, int channels, int frames) override {
    if (dirty_) {
      retarget();
      for (std::size_t i = 0; i < now_.size(); ++i) step_[i] = (target_[i] - now_[i]) * both(1.0 / rampFrames_);
      ramp_ = rampFrames_;
    }
    hot_ = false;
    const int second = channels > 1 ? 1 : 0;
    for (int i = 0; i < frames; ++i) {
      if (ramp_ > 0) {
        if (--ramp_ == 0) now_ = target_;
        else
          for (std::size_t k = 0; k < now_.size(); ++k) now_[k] += step_[k];
      }
      const D2 x = {static_cast<double>(in[0][i]), static_cast<double>(in[second][i])};
      const D2 y = oversampler_.tick(x * now_[kIn], [this](D2 v) { return tick(v); }) * now_[kOut];
      out[0][i] = static_cast<float>(y[0]);
      if (second) out[1][i] = static_cast<float>(y[1]);
    }
  }

  bool overload() const override { return hot_; }

private:
  enum : std::size_t { kIn = 5 * static_cast<std::size_t>(kSections), kOut, kLoad, kLoadDivider, kValues };
  using Values = std::array<D2, kValues>;
  struct State {
    D2 s1{}, s2{};
  };

  void retarget() {
    dirty_ = false;
    for (int p = 0; p < kParts; ++p) {
      const auto i = static_cast<std::size_t>(p);
      const int key = keyOf(p, setting_);
      if (key == keys_[i]) continue;
      keys_[i] = key;
      const bool band = p == kFilterLow || p == kFilterHigh;
      designs_[i] = band ? filters_[setting_.filter ? 1 : 0][p == kFilterLow ? 0 : 1] : design(p, setting_, rate_);
      store(p, designs_[i].section);
    }
    store(kRest, restOf([this](int p) -> const Design& { return designs_[static_cast<std::size_t>(p)]; }, rate_));
    const double load = loadSiemens(setting_.trim);
    target_[kIn] = both(kVolts * inputGain(setting_.trim));
    target_[kOut] = both(turns(setting_.trim) * makeup_ / kVolts);
    target_[kLoad] = both(load);
    target_[kLoadDivider] = both(1.0 / (1.0 + kCopper * load));
  }

  void store(int part, const Section& s) {
    const std::array<double, 5> c = {s.b0, s.b1, s.b2, s.a1, s.a2};
    for (std::size_t k = 0; k < 5; ++k) target_[5 * static_cast<std::size_t>(part) + k] = both(c[k]);
  }
  const D2* coefficients(int part) const { return now_.data() + 5 * part; }

  void advance(int part, D2 x, D2 y) {
    const D2* c = coefficients(part);
    State& s = state_[static_cast<std::size_t>(part)];
    s.s1 = c[1] * x - c[3] * y + s.s2;
    s.s2 = c[2] * x - c[4] * y;
  }
  D2 filter(int part, D2 x) {
    const D2 y = coefficients(part)[0] * x + state_[static_cast<std::size_t>(part)].s1;
    advance(part, x, y);
    return y;
  }

  D2 limit(D2 v, double knee, double room) {
    const D2 over = vabs(v) - both(knee);
    if (over[0] <= 0.0 && over[1] <= 0.0) return v;
    hot_ = true;
    const D2 o = vmax(over, D2{});
    const D2 lost = o - both(room) * o / (both(room) + o);
    return vec::select(v > D2{}, v - lost, v + lost);
  }

  D2 buffer(D2 v) {
    if (v[0] > kBufferSpan - 0.9 || v[1] > kBufferSpan - 0.9 || v[0] < -13.3 || v[1] < -13.3) {
      hot_ = true;
      const D2 o = vmax(v - both(kBufferSpan - 0.9), D2{});
      v = v - o + both(0.6) * o / (both(0.6) + o);
      const D2 u = vmax(both(-13.3) - v, D2{});
      v = v + u - both(0.6) * u / (both(0.6) + u);
    }
    return v + bend(v);
  }

  static D2 bend(D2 v) {
    const D2 u = v * both(1.0 / kBufferSpan);
    D2 log;
    const D2 a = vabs(u);
    if (a[0] < 0.18 && a[1] < 0.18) {
      log = -u * (both(1.0) + u * (both(0.5) + u * (both(1.0 / 3.0) + u * (both(0.25) + u * both(0.2)))));
    } else {
      const D2 t = u / (both(2.0) - u), q = t * t;
      log = both(-2.0) * t *
            (both(1.0) +
             q * (both(1.0 / 3.0) + q * (both(0.2) + q * (both(1.0 / 7.0) + q * (both(1.0 / 9.0) + q * both(0.17))))));
    }
    return both(kThermal) * log - both(kBufferDrop) * v;
  }

  D2 amplifier(D2& output, D2 wanted, D2 slope, double rail) {
    const D2 step = vmin(vmax(wanted - output, -maxStep_), maxStep_), r = step * perStep_;
    const D2 lag = both(kSlewError) * slope * r * (both(1.0) + both(1.0 / 3.0) * r * r);
    output = limit(output + step - lag, rail - kKnee, kKnee);
    return output;
  }

  D2 tick(D2 v) {
    {
      const D2 b0 = coefficients(kHfBoost)[0], slope = both(1.0) / b0;
      const D2 s1 = state_[kHfBoost].s1, input = v;
      v = amplifier(amp1_, (input - s1) * slope, slope, kRail1);
      advance(kHfBoost, v, b0 * v + s1);
    }
    v = buffer(filter(kFilterHigh, filter(kFilterLow, v)));
    v = buffer(filter(kHfCut, v));
    v = buffer(filter(kMfCut, v));
    v = filter(kRest, filter(kLfCut, v));

    {
      const D2 m0 = coefficients(kMfBoost)[0], l0 = coefficients(kLfBoost)[0];
      const D2 m1 = state_[kMfBoost].s1 + bend_, l1 = state_[kLfBoost].s1;
      const D2 slope = both(1.0) / (m0 * l0);
      v = amplifier(amp2_, (v - l1 - l0 * m1) * slope, slope, kRail2);
      const D2 middle = m0 * v + state_[kMfBoost].s1;
      advance(kMfBoost, v, middle);
      const D2 buffered = middle + bend_;
      advance(kLfBoost, buffered, l0 * buffered + l1);
      bend_ = bend(middle);
    }

    const D2 relative = flux_ * both(1.0 / kFluxKnee), square = relative * relative;
    const D2 magnetising = flux_ * both(1.0 / kInductance) * (both(1.0) + square * square);
    const D2 winding = (v - coupling_ - magnetising * both(kCopper)) * now_[kLoadDivider];
    const D2 current = winding * now_[kLoad] + magnetising;
    coupling_ += (current - coupling_ * both(1.0 / kCouplingOhm)) * dtPerFarad_;
    flux_ = vmin(vmax(flux_ + winding * dt_, both(-0.4)), both(0.4));
    return winding;
  }

  double makeup_ = 1.0;
  double rate_ = 192000.0;
  D2 maxStep_{}, perStep_{}, dt_{}, dtPerFarad_{};
  StereoOversampler oversampler_;
  Setting setting_;
  std::array<int, kParts> keys_{};
  Values now_{}, target_{}, step_{};
  int rampFrames_ = 960, ramp_ = 0;
  bool dirty_ = false, hot_ = false;
  std::array<Design, kParts> designs_{};
  std::array<std::array<Design, 2>, 2> filters_{};
  std::array<State, kSections> state_{};
  D2 amp1_{}, amp2_{}, bend_{}, coupling_{}, flux_{};
};

struct DesignCache {
  double rate = 0.0;
  std::array<std::unordered_map<int, Design>, kParts> designs;

  const Design& get(int part, const Setting& s) {
    auto& known = designs[static_cast<std::size_t>(part)];
    const int key = keyOf(part, s);
    const auto found = known.find(key);
    return found != known.end() ? found->second : known.emplace(key, design(part, s, rate)).first->second;
  }
};

void response(const float* p, const ResponseSetup& setup, const double* hz, int count, double* db) {
  thread_local std::unique_ptr<DesignCache> cache;
  const double rate = setup.sampleRate * factorFor(setup.sampleRate, setup.oversampling);
  if (!cache || cache->rate != rate) {
    cache = std::make_unique<DesignCache>();
    cache->rate = rate;
  }
  Setting s;
  for (int c = 0; c < kCount; ++c) s.set(c, p[c]);
  std::array<Section, kSections> parts;
  for (int k = 0; k < kParts; ++k) parts[static_cast<std::size_t>(k)] = cache->get(k, s).section;
  parts[kRest] = restOf([&s](int k) -> const Design& { return cache->get(k, s); }, rate);
  const double level = makeup();
  const auto section = [&parts](int k) -> const Section& { return parts[static_cast<std::size_t>(k)]; };
  for (int i = 0; i < count; ++i)
    db[i] = 20.0 * std::log10(level * chainGain(section, s.trim, hz[i], rate) + 1e-12);
}

template <std::size_t N>
double between(const std::array<double, N>& values, double position) {
  const double x = std::clamp(position, 0.0, 1.0) * static_cast<double>(N - 1);
  const auto i = std::min(static_cast<std::size_t>(x), N - 2);
  return values[i] + (x - static_cast<double>(i)) * (values[i + 1] - values[i]);
}
double gainDb(double position) {
  static const std::array<double, kGainSteps> values = [] {
    std::array<double, kGainSteps> v{};
    for (std::size_t i = 0; i < 6; ++i) {
      v[5 + i] = kGainDb[i];
      v[5 - i] = -kGainDb[i];
    }
    return v;
  }();
  return between(values, position);
}
double trimDb(double position) {
  static const std::array<double, kTrimSteps> values = [] {
    std::array<double, kTrimSteps> v{};
    const auto level = [](int trim) {
      return inputGain(trim) * turns(trim) * std::abs(transformer(trim, 1000.0)) * (1.0 + 200.0 / trimShunt(trim));
    };
    for (int i = 0; i < kTrimSteps; ++i)
      v[static_cast<std::size_t>(i)] = 20.0 * std::log10(level(i) / level(kTrimUnity));
    return v;
  }();
  return between(values, position);
}
double lfHz(double position) { return between(kLfHz, position); }
double mfHz(double position) { return between(kMfHz, position); }
double hfHz(double position) { return between(kHfHz, position); }

Model describe() {
  const auto gain = [](const char* id, const char* name, const char* longName, const char* lane, float row) {
    return Control{.id = id, .name = name, .longName = longName, .laneName = lane, .value = gainDb, .steps = kGainSteps,
                   .centered = true, .place = {0.0f, row}};
  };
  const auto freq = [](const char* id, const char* longName, const char* lane, double (*value)(double), float row) {
    return Control{.id = id, .name = "Freq", .longName = longName, .laneName = lane, .unit = Unit::Hz, .value = value,
                   .steps = kFreqSteps, .place = {1.0f, row}};
  };
  const auto button = [](const char* id, const char* name, const char* longName, const char* lane, float row) {
    return Control{.id = id, .name = name, .longName = longName, .laneName = lane, .unit = Unit::None, .def = 0.0f,
                   .isSwitch = true, .place = {2.0f, row}};
  };
  Model m;
  m.id = "discrete550";
  m.name = "Discrete 550";
  m.shortName = "D550";
  m.about = "1970s module: three stepped bands, more gain = narrower";
  m.controls = {
      {.id = "discrete550.trim", .name = "Trim",
       .longName = "Trim (wiring of input, amplifier and output)", .laneName = "Trim",
       .value = trimDb, .def = static_cast<float>(kTrimUnity) / static_cast<float>(kTrimSteps - 1),
       .steps = kTrimSteps, .place = {0.0f, 0.0f}},
      gain("discrete550.hfGain", "HF", "High band - gain", "HF", 1.0f),
      freq("discrete550.hfFreq", "Highs - frequency", "HF Freq", hfHz, 1.0f),
      button("discrete550.hfShelf", "SHLF", "High band: shelf instead of bell", "HF Shelf", 1.0f),
      gain("discrete550.mfGain", "MF", "Mid band - gain", "MF", 2.0f),
      freq("discrete550.mfFreq", "Mid band - frequency", "MF Freq", mfHz, 2.0f),
      gain("discrete550.lfGain", "LF", "Low band - gain", "LF", 3.0f),
      freq("discrete550.lfFreq", "Lows - frequency", "LF Freq", lfHz, 3.0f),
      button("discrete550.lfShelf", "SHLF", "Low band: shelf instead of bell", "LF Shelf", 3.0f),
      button("discrete550.filter", "FLTR", "Band-pass filter: 50 Hz to 15 kHz", "Filter", 0.0f),
  };
  m.bands = {
      {.name = "Trim", .shape = Band::Shape::Level, .gain = kTrim, .fixedHz = 20.0},
      {.name = "Filter", .shape = Band::Shape::LowCut, .enable = kFilter, .fixedHz = 50.0},
      {.name = "LF", .gain = kLfGain, .freq = kLfFreq, .alternate = kLfShelf, .alternateShape = Band::Shape::LowShelf},
      {.name = "MF", .gain = kMfGain, .freq = kMfFreq},
      {.name = "HF", .gain = kHfGain, .freq = kHfFreq, .alternate = kHfShelf, .alternateShape = Band::Shape::HighShelf},
  };
  m.panel = {Panel::Arrange::Grid, 3, 4};
  m.response = response;
  m.create = [](const KernelSetup& setup) -> std::unique_ptr<Kernel> {
    return std::make_unique<Discrete550Kernel>(setup);
  };
  return m;
}

}

const Model& discrete550Model();
const Model& discrete550Model() {
  static const Model model = describe();
  return model;
}

}
