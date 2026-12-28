#include "analogpack/eq/EqModel.h"
#include "analogpack/eq/parts/ConsoleParts.h"

#include <cmath>

namespace analogpack::channeleq {
namespace {
using namespace parts;
using namespace parts::console;

enum : int { kTrim, kHp, kLp, kHfGain, kHfFreq, kHmfTimes3, kHmfGain, kHmfFreq, kHmfQ, kLmfGain, kLmfFreq, kLmfQ,
             kLfGain, kLfFreq, kLmfBy3, kCount };

constexpr OpAmp kAmp = ne5534(22.0);

constexpr double kSupply = 18.0 - 14 * 0.004 * 10.0;

struct Sum {
  int in, plus, out;
};
Sum summer(AnalogNet& net, int in, double feedbackFarads, double load) {
  const int minus = net.node(), plus = net.node(), out = net.opamp(plus, minus, kAmp, kSupply);
  net.r(in, minus, 10e3);
  net.r(minus, out, 10e3);
  if (feedbackFarads > 0.0) net.c(minus, out, feedbackFarads);
  net.r(plus, kGround, 5.11e3);
  net.r(out, kGround, load);
  net.output(out);
  return {in, plus, out};
}

int gainPot22(AnalogNet& net, int a, int b, double position) {
  const int wiper = net.node(), tap = net.node();
  net.r(tap, kGround, 4.7e3);
  net.pot(a, wiper, b, tap, 22e3, position);
  return wiper;
}

struct MidG {
  double farads, extra;
  double feedback;
  double preset;
};
constexpr MidG kHmf = {1.72e-9, 3.3e-9, 100e-12, 241.5};
constexpr MidG kLmf = {15e-9, 47e-9, 100e-12, 240.5};

double ratioG(const MidG& mid, double q) {
  const double ladder = 1.0 / (1.0 / 1e3 + 1.0 / 10e3);
  return (1.5e3 + ladder * (1.0 - logTaper(q))) / (1.5e3 + ladder + 1.2e3 + mid.preset);
}

int midBandG(AnalogNet& net, const MidG& mid, int wiper, double freq, double q, bool extra) {
  const double pot = 47e3 * remaining(freq), t = logTaper(q);
  const int s = net.node(), minus = net.node(), plus = net.node(), a = net.node(), b = net.node();
  net.r(wiper, s, 5.1e3 + pot);
  net.c(s, minus, mid.farads);
  net.c(s, a, mid.extra);
  net.closed(a, minus, extra);
  net.r(a, minus, 10e6);
  const int out = net.opamp(plus, minus, kAmp, kSupply);
  net.r(minus, out, 5.1e3 + pot);
  net.c(minus, out, mid.farads);
  net.c(out, b, mid.extra);
  net.closed(b, minus, extra);
  net.r(b, minus, 10e6);
  const int top = net.node(), bottom = net.node();
  net.r(out, top, 1.2e3 + mid.preset);
  net.r(top, bottom, 1e3);
  net.pot(top, plus, bottom, 10e3, t);
  net.r(plus, kGround, 100e3);
  net.r(bottom, kGround, 1.5e3);
  const int minus2 = net.node(), out2 = net.opamp(out, minus2, kAmp, kSupply);
  net.r(minus2, kGround, 2.2e3);
  net.r(minus2, out2, std::max(1.0, 10e3 * t));
  net.c(minus2, out2, mid.feedback);
  return out2;
}

int leave(AnalogNet& net, int from) {
  const int after = net.node(), pin = net.node();
  net.c(from, after, 100e-6);
  net.r(after, kGround, 10e3);
  net.r(after, pin, 10.0);
  return pin;
}

bool build(int stage, const double* p, AnalogNet& net) {
  switch (stage) {
    case 0:
      lineInput(net, p[kTrim], 5e3);
      return true;
    case 1: {
      const int source = net.input(100.0), in = net.node();
      net.c(source, in, 100e-6);
      net.r(source, kGround, 100e3);
      const Sum sum = summer(net, in, 22e-12, 5e3);
      const int wiper = gainPot22(net, sum.in, sum.out, p[kHfGain]);
      const double r = remaining(p[kHfFreq]);
      const int m = net.node(), plus = net.node();
      net.c(wiper, m, 26.7e-9);
      net.c(m, plus, 26.7e-9);
      net.r(plus, kGround, 5.1e3 + 47e3 * r);
      const int out = net.follower(plus, kAmp, kSupply);
      net.r(m, out, 2.4e3 + 23.5e3 * r);
      net.r(out, sum.plus, 6.19e3);
      return true;
    }
    case 2:
    case 4: {
      const bool high = stage == 2;
      const MidG& mid = high ? kHmf : kLmf;
      const Sum sum = summer(net, net.input(10.0), high ? 0.0 : 33e-12, high ? 5e3 : 550.0);
      const int wiper = gainPot22(net, sum.in, sum.out, 1.0 - p[high ? kHmfGain : kLmfGain]);
      const int band = midBandG(net, mid, wiper, p[high ? kHmfFreq : kLmfFreq], p[high ? kHmfQ : kLmfQ],
                                high ? p[kHmfTimes3] < 0.5 : p[kLmfBy3] >= 0.5);
      net.r(band, sum.plus, 1.1e3);
      return true;
    }
    case 3: {
      const Sum sum = summer(net, net.input(10.0), 0.0, 5e3);
      const double pot = 47e3 * remaining(p[kLfFreq]);
      const int a = net.node(), b = net.node();
      net.r(sum.in, a, 1e3);
      net.r(sum.out, b, 1e3);
      net.c(a, b, 33e-9);
      const int wiper = gainPot22(net, a, b, p[kLfGain]), plus = net.node();
      net.r(wiper, kGround, 100e3);
      net.r(wiper, plus, 2.2e3 + pot);
      net.c(plus, kGround, 15e-9);
      const int low = net.follower(plus, kAmp, kSupply), coupled = net.node(), plus2 = net.node();
      net.c(low, coupled, 220e-6);
      net.r(coupled, sum.plus, 5.62e3);
      net.c(low, plus2, 470e-9);
      net.r(plus2, kGround, 2.2e3 + pot);
      net.r(net.follower(plus2, kAmp, kSupply), sum.plus, 137e3);
      return true;
    }
    case 5: {
      if (p[kHp] < kOffZone) return false;
      const int in = net.input(10.0), coupled = net.node(), divided = net.node(), plus = net.node();
      net.c(in, coupled, 100e-6);
      net.r(coupled, divided, 301.0);
      net.r(divided, kGround, 301.0);
      net.c(divided, plus, 220e-9);
      net.r(plus, kGround, 1e6);
      net.r(plus, kGround, 1.8e3 + 47e3 * remaining(beyondOff(p[kHp])));
      net.output(net.follower(plus, kAmp, kSupply));
      return true;
    }
    case 6: {
      if (p[kHp] < kOffZone) return false;
      const double ohms = 1.8e3 + 47e3 * remaining(beyondOff(p[kHp]));
      const int in = net.input(0.1), a = net.node(), plus = net.node(), minus = net.node();
      net.c(in, a, 220e-9);
      net.c(a, plus, 220e-9);
      net.r(plus, kGround, ohms);
      const int out = net.opamp(plus, minus, kAmp, kSupply);
      net.r(minus, out, 5.11e3);
      net.r(minus, kGround, 5.11e3);
      const int pin = leave(net, out);
      net.r(a, pin, ohms);
      net.r(pin, kGround, 5e3);
      net.output(pin);
      return true;
    }
    default: {
      if (p[kLp] > 1.0 - kOffZone) return false;
      const double pot = 10e3 * beyondOff(1.0 - p[kLp]);
      const int in = net.input(10.0), coupled = net.node(), a = net.node(), plus = net.node();
      net.r(in, kGround, 10e3);
      net.c(in, coupled, 100e-6);
      net.r(coupled, kGround, 10e3);
      net.r(coupled, a, 470.0 + pot);
      net.r(a, plus, 470.0 + pot);
      net.c(plus, kGround, 3.3e-9);
      const int out = net.follower(plus, kAmp, kSupply), pin = leave(net, out);
      net.c(a, out, 6.8e-9);
      net.r(pin, kGround, 10e3);
      net.output(pin);
      return true;
    }
  }
}

std::uint32_t uses(int stage) {
  const auto bits = [](auto... c) { return ((1u << c) | ...); };
  switch (stage) {
    case 0: return bits(kTrim);
    case 1: return bits(kHfGain, kHfFreq);
    case 2: return bits(kHmfGain, kHmfFreq, kHmfQ, kHmfTimes3);
    case 3: return bits(kLfGain, kLfFreq);
    case 4: return bits(kLmfGain, kLmfFreq, kLmfQ, kLmfBy3);
    case 5:
    case 6: return bits(kHp);
    default: return bits(kLp);
  }
}

constexpr double kGain = 1.034 / kLineLoss;

constexpr NetCircuit kCircuit = {.stages = 8, .controls = kCount, .build = build, .uses = uses,
                                 .switches = (1u << kHmfTimes3) | (1u << kLmfBy3), .gain = kGain};

std::vector<float> neutral() {
  std::vector<float> p(kCount, 0.5f);
  p[kHp] = p[kHmfTimes3] = p[kLmfBy3] = 0.0f;
  p[kLp] = 1.0f;
  return p;
}
template <int control>
double gainDb(double position) {
  static const GainScale scale(kCircuit, neutral(), control);
  return scale(position);
}
double hfHz(double p) {
  static const ShelfScale scale(kCircuit, neutral(), kHfGain, kHfFreq, true);
  return scale(p);
}
double lfHz(double p) {
  static const ShelfScale scale(kCircuit, neutral(), kLfGain, kLfFreq, false);
  return scale(p);
}
double midHzG(double farads, double p) { return 1.0 / (kTau * farads * (5.1e3 + 47e3 * remaining(p))); }
double hmfHz(double p) { return midHzG(kHmf.farads + kHmf.extra, p); }
double lmfHz(double p) { return midHzG(kLmf.farads, p); }
double midQG(const MidG& mid, double q) {
  const double k = ratioG(mid, q);
  return (1.0 - k) / (2.0 - 3.0 * k);
}
double hpHz(double p) {
  if (p < kOffZone) return 0.0;
  return 1.0 / (kTau * 220e-9 * (1.8e3 + 47e3 * remaining(beyondOff(p))));
}
double lpHz(double p) {
  if (p > 1.0 - kOffZone) return kOffHz;
  return std::min(0.99 * kOffHz, 1.0 / (kTau * std::sqrt(6.8e-9 * 3.3e-9) * (470.0 + 10e3 * beyondOff(1.0 - p))));
}

std::string hpText(double p) { return filterText(hpHz(p)); }
std::string lpText(double p) { return filterText(lpHz(p)); }
bool hpParse(const std::string& t, double& p) { return parseFilter(t, hpHz, 0.0, p); }
bool lpParse(const std::string& t, double& p) { return parseFilter(t, lpHz, 1.0, p); }

Model describe() {
  Model m;
  m.id = "consoleg292";
  m.name = "Console G";
  m.shortName = "G292";
  m.about = "The next generation: four stages, mids with x3 and /3";
  m.controls = {
      {.id = "consoleg292.trim", .name = "Trim", .longName = "Trim (line input)", .laneName = "Trim",
       .value = gainDb<kTrim>, .centered = true, .place = {0, 0}},
      {.id = "consoleg292.hp", .name = "HP", .longName = "High-pass, 18 dB/octave", .laneName = "HP",
       .unit = Unit::Hz, .value = hpHz, .def = 0.0f, .place = {1, 0}, .text = hpText, .parse = hpParse},
      {.id = "consoleg292.lp", .name = "LP", .longName = "Low-pass, 12 dB/octave", .laneName = "LP",
       .unit = Unit::Hz, .value = lpHz, .def = 1.0f, .place = {2, 0}, .text = lpText, .parse = lpParse},
      {.id = "consoleg292.hfGain", .name = "HF", .longName = "Highs (HF)", .laneName = "HF", .value = gainDb<kHfGain>,
       .centered = true, .place = {0, 1}},
      {.id = "consoleg292.hfFreq", .name = "Freq", .longName = "Highs - frequency", .laneName = "HF Freq",
       .unit = Unit::Hz, .value = hfHz, .place = {1, 1}},
      {.id = "consoleg292.hmfTimes3", .name = "HMFx3", .longName = "High mids: frequency times three",
       .laneName = "HMF x3", .unit = Unit::None, .def = 0.0f, .isSwitch = true, .place = {2, 1}},
      {.id = "consoleg292.hmfGain", .name = "HMF", .longName = "High mids", .laneName = "HMF",
       .value = gainDb<kHmfGain>, .centered = true, .place = {0, 2}},
      {.id = "consoleg292.hmfFreq", .name = "Freq", .longName = "High mids - frequency", .laneName = "HMF Freq",
       .unit = Unit::Hz, .value = hmfHz, .place = {1, 2}},
      {.id = "consoleg292.hmfQ", .name = "Q", .longName = "High mids - Q", .laneName = "HMF Q",
       .unit = Unit::Q, .value = [](double p) { return midQG(kHmf, p); }, .place = {2, 2}},
      {.id = "consoleg292.lmfGain", .name = "LMF", .longName = "Low mids", .laneName = "LMF",
       .value = gainDb<kLmfGain>, .centered = true, .place = {0, 3}},
      {.id = "consoleg292.lmfFreq", .name = "Freq", .longName = "Low mids - frequency", .laneName = "LMF Freq",
       .unit = Unit::Hz, .value = lmfHz, .place = {1, 3}},
      {.id = "consoleg292.lmfQ", .name = "Q", .longName = "Low mids - Q", .laneName = "LMF Q",
       .unit = Unit::Q, .value = [](double p) { return midQG(kLmf, p); }, .place = {2, 3}},
      {.id = "consoleg292.lfGain", .name = "LF", .longName = "Lows (LF)", .laneName = "LF", .value = gainDb<kLfGain>,
       .centered = true, .place = {0, 4}},
      {.id = "consoleg292.lfFreq", .name = "Freq", .longName = "Lows - frequency", .laneName = "LF Freq",
       .unit = Unit::Hz, .value = lfHz, .place = {1, 4}},
      {.id = "consoleg292.lmfBy3", .name = "LMF/3", .longName = "Low mids: frequency divided by three",
       .laneName = "LMF /3", .unit = Unit::None, .def = 0.0f, .isSwitch = true, .place = {2, 4}},
  };
  m.bands = {
      {.name = "Trim", .shape = Band::Shape::Level, .gain = kTrim, .fixedHz = 20.0},
      {.name = "HP", .shape = Band::Shape::LowCut, .freq = kHp},
      {.name = "LF", .shape = Band::Shape::LowShelf, .gain = kLfGain, .freq = kLfFreq},
      {.name = "LMF", .gain = kLmfGain, .freq = kLmfFreq, .width = kLmfQ, .range = kLmfBy3,
       .rangeFactor = kLmf.farads / (kLmf.farads + kLmf.extra)},
      {.name = "HMF", .gain = kHmfGain, .freq = kHmfFreq, .width = kHmfQ, .range = kHmfTimes3,
       .rangeFactor = (kHmf.farads + kHmf.extra) / kHmf.farads},
      {.name = "HF", .shape = Band::Shape::HighShelf, .gain = kHfGain, .freq = kHfFreq},
      {.name = "LP", .shape = Band::Shape::HighCut, .freq = kLp},
  };
  m.panel = {Panel::Arrange::Grid, 3, 5};
  m.response = [](const float* p, const ResponseSetup&, const double* hz, int count, double* db) {
    static thread_local NetResponse response(kCircuit);
    response(p, hz, count, db);
  };
  m.create = [](const KernelSetup& s) { return makeNetKernel(kCircuit, s); };
  return m;
}

}

const Model& consoleG292Model();
const Model& consoleG292Model() {
  static const Model model = describe();
  return model;
}

}
