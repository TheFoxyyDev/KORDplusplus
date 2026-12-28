#include "analogpack/eq/EqModel.h"
#include "analogpack/eq/parts/ConsoleParts.h"

#include <cmath>

namespace analogpack::channeleq {
namespace {
using namespace parts;
using namespace parts::console;

enum : int { kTrim, kHp, kLp, kHfGain, kHfFreq, kHfBell, kHmfGain, kHmfFreq, kHmfQ, kLmfGain, kLmfFreq, kLmfQ, kLfGain,
             kLfFreq, kLfBell, kCount };

constexpr OpAmp kAmp = ne5534(22.0);
constexpr OpAmp kFast = ne5534(10.0);

constexpr double kSupply = 18.0 - 13 * 0.004 * 22.0;
constexpr double kFetOn = 50.0;

constexpr Mid kHmf = {3.0e3, 3.6e3, 4.7e-9, 177.9};
constexpr Mid kLmf = {3.0e3, 3.6e3, 22e-9, 182.3};
constexpr double kHfPreset = 1983.3, kLfPreset = 740.3;
constexpr double kLf = 80e-9;
constexpr double kHpGain = 2.0;

void feedback(AnalogNet& net, int from, int x, int plus, double preset, bool bell) {
  const int fet = net.node();
  net.closed(from, fet, bell, kFetOn);
  net.r(from, fet, 100e3);
  net.c(fet, x, 100e-6);
  net.r(x, plus, 2.4e3 + preset);
  net.r(plus, kGround, 5.1e3);
}
int inverter(AnalogNet& net, int from, double extraOhms, double extraFarads, bool bell) {
  const int after = net.node(), minus = net.node();
  net.c(from, after, 100e-6);
  net.r(after, minus, 3e3);
  const int out = net.opamp(kGround, minus, kFast, kSupply), a = net.node(), b = net.node();
  net.r(minus, out, 43e3);
  net.r(minus, a, extraOhms);
  net.c(a, b, extraFarads);
  net.closed(b, out, bell, kFetOn);
  net.r(b, out, 100e3);
  return out;
}

int highBand(AnalogNet& net, int wiper, double freq, bool bell) {
  const double pot = 50e3 * remaining(freq);
  const int in = net.node(), s = net.node(), minus = net.node(), plus = net.node(), x = net.node();
  net.r(wiper, in, std::max(1.0, pot));
  net.c(wiper, in, 220e-12);
  net.r(in, s, 3.0e3);
  net.c(s, minus, 2.2e-9);
  const int out = net.opamp(plus, minus, kAmp, kSupply);
  net.r(minus, out, 3.6e3 + pot);
  net.c(minus, out, 220e-12);
  net.c(minus, x, 2.2e-9);
  feedback(net, out, x, plus, kHfPreset, bell);
  return inverter(net, out, 33e3, 2.2e-6, bell);
}

int lowBand(AnalogNet& net, int wiper, double freq, bool bell) {
  const double pot = 50e3 * remaining(freq);
  const int a = net.node(), b = net.node(), minus = net.node(), plus = net.node(), x = net.node();
  net.r(wiper, a, std::max(1.0, pot));
  net.c(a, b, kLf);
  net.closed(a, b, !bell);
  net.r(b, minus, 4.3e3);
  const int out = net.opamp(plus, minus, kAmp, kSupply);
  net.r(minus, out, 4.7e3 + pot);
  net.c(minus, out, kLf);
  feedback(net, out, x, plus, kLfPreset, bell);
  return inverter(net, out, 7.5e3, 100e-6, bell);
}

int coupling(AnalogNet& net, int from, int tapTo) {
  const int middle = net.node(), after = net.node();
  net.c(from, middle, 220e-6);
  net.c(middle, after, 220e-6);
  net.r(middle, kGround, 1e6);
  net.r(middle, tapTo, 100e3);
  net.r(after, kGround, 10e3);
  return after;
}

bool build(int stage, const double* p, AnalogNet& net) {
  switch (stage) {
    case 0:
      lineInput(net, p[kTrim], 3e3);
      return true;
    case 1:
    case 2: {
      const bool high = stage == 1;
      int in = 0;
      if (high) {
        const int source = net.input(100.0), middle = net.node();
        in = net.node();
        net.c(source, middle, 220e-6);
        net.c(middle, in, 220e-6);
        net.r(middle, kGround, 90.9e3);
      } else {
        in = net.input(0.1);
      }
      const int minus = net.node(), out = net.opamp(kGround, minus, kFast, kSupply);
      net.r(in, minus, 4.75e3);
      net.r(minus, out, 4.75e3);
      net.c(minus, out, 220e-12);
      const int mid = gainPot(net, in, out, p[high ? kHmfGain : kLmfGain]);
      const int edge = gainPot(net, in, out, p[high ? kHfGain : kLfGain]);
      const int midOut = high ? midBand(net, kHmf, mid, p[kHmfFreq], p[kHmfQ], kSupply)
                              : midBand(net, kLmf, mid, p[kLmfFreq], p[kLmfQ], kSupply);
      const int edgeOut = high ? highBand(net, edge, p[kHfFreq], p[kHfBell] >= 0.5)
                               : lowBand(net, edge, p[kLfFreq], p[kLfBell] >= 0.5);
      net.r(midOut, minus, 4.75e3);
      net.r(edgeOut, minus, 4.75e3);
      net.r(mid, edgeOut, 12e3);
      net.r(edge, midOut, 12e3);
      net.r(out, kGround, high ? 3e3 : 600.0);
      net.output(out);
      return true;
    }
    case 3: {
      if (p[kHp] < kOffZone) return false;
      const int in = net.input(0.1), coupled = coupling(net, in, in), divided = net.node(), plus = net.node();
      net.r(coupled, divided, 300.0 * (kHpGain - 1.0));
      net.r(divided, kGround, 300.0);
      net.c(divided, plus, 220e-9);
      net.r(plus, kGround, 1e6);
      net.r(plus, kGround, 1.8e3 + 47e3 * remaining(beyondOff(p[kHp])));
      net.output(net.follower(plus, kAmp, kSupply));
      return true;
    }
    case 4: {
      if (p[kHp] < kOffZone) return false;
      const double ohms = 1.8e3 + 47e3 * remaining(beyondOff(p[kHp]));
      const int in = net.input(0.1), a = net.node(), plus = net.node(), minus = net.node();
      net.c(in, a, 220e-9);
      net.c(a, plus, 220e-9);
      net.r(plus, kGround, ohms);
      const int out = net.opamp(plus, minus, kFast, kSupply);
      net.r(minus, out, 7.5e3);
      net.r(minus, kGround, 7.5e3 / (kHpGain - 1.0));
      const int pin = net.node();
      net.r(coupling(net, out, out), pin, 10.0);
      net.r(a, pin, ohms);
      net.r(pin, kGround, 5e3);
      net.output(pin);
      return true;
    }
    default: {
      if (p[kLp] > 1.0 - kOffZone) return false;
      const double pot = 10e3 * beyondOff(1.0 - p[kLp]);
      const int in = net.input(10.0), a = net.node(), plus = net.node();
      net.r(in, kGround, 10e3);
      net.r(coupling(net, in, kGround), a, 680.0 + pot);
      net.r(a, plus, 680.0 + pot);
      net.c(plus, kGround, 3.3e-9);
      const int out = net.follower(plus, kAmp, kSupply);
      net.c(a, out, 6.8e-9);
      const int pin = net.node();
      net.r(coupling(net, out, out), pin, 10.0);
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
    case 1: return bits(kHfGain, kHfFreq, kHfBell, kHmfGain, kHmfFreq, kHmfQ);
    case 2: return bits(kLfGain, kLfFreq, kLfBell, kLmfGain, kLmfFreq, kLmfQ);
    case 3:
    case 4: return bits(kHp);
    default: return bits(kLp);
  }
}

constexpr double kGain = 1.0459 / kLineLoss;

constexpr NetCircuit kCircuit = {.stages = 6, .controls = kCount, .build = build, .uses = uses,
                                 .switches = (1u << kHfBell) | (1u << kLfBell), .gain = kGain};

template <int control>
double gainDb(double position) {
  static const GainScale scale = [] {
    std::vector<float> neutral(kCount, 0.5f);
    neutral[kHp] = 0.0f;
    neutral[kLp] = 1.0f;
    neutral[kHfBell] = neutral[kLfBell] = 0.0f;
    return GainScale(kCircuit, neutral, control);
  }();
  return scale(position);
}

double hpHz(double p) {
  if (p < kOffZone) return 0.0;
  return 1.0 / (kTau * 220e-9 * (1.8e3 + 47e3 * remaining(beyondOff(p))));
}
double lpHz(double p) {
  if (p > 1.0 - kOffZone) return kOffHz;
  return std::min(0.99 * kOffHz, 1.0 / (kTau * std::sqrt(6.8e-9 * 3.3e-9) * (680.0 + 10e3 * beyondOff(1.0 - p))));
}
double hfHz(double p) {
  const double pot = 50e3 * remaining(p);
  return 1.0 / (kTau * 2.2e-9 * std::sqrt((3.0e3 + pot) * (3.6e3 + pot)));
}
double lfHz(double p) {
  const double pot = 50e3 * remaining(p);
  return 1.0 / (kTau * kLf * std::sqrt((4.3e3 + pot) * (4.7e3 + pot)));
}

std::string hpText(double p) { return filterText(hpHz(p)); }
std::string lpText(double p) { return filterText(lpHz(p)); }
bool hpParse(const std::string& t, double& p) { return parseFilter(t, hpHz, 0.0, p); }
bool lpParse(const std::string& t, double& p) { return parseFilter(t, lpHz, 1.0, p); }

Model describe() {
  Model m;
  m.id = "consolee242";
  m.name = "Console E Black";
  m.shortName = "E242";
  m.about = "The same console, later card: ±18 dB, steeper high-pass";
  m.controls = {
      {.id = "consolee242.trim", .name = "Trim", .longName = "Trim (line input)", .laneName = "Trim",
       .value = gainDb<kTrim>, .centered = true, .place = {0, 0}},
      {.id = "consolee242.hp", .name = "HP", .longName = "High-pass, 18 dB/octave", .laneName = "HP",
       .unit = Unit::Hz, .value = hpHz, .def = 0.0f, .place = {1, 0}, .text = hpText, .parse = hpParse},
      {.id = "consolee242.lp", .name = "LP", .longName = "Low-pass, 12 dB/octave", .laneName = "LP",
       .unit = Unit::Hz, .value = lpHz, .def = 1.0f, .place = {2, 0}, .text = lpText, .parse = lpParse},
      {.id = "consolee242.hfGain", .name = "HF", .longName = "Highs (HF)", .laneName = "HF", .value = gainDb<kHfGain>,
       .centered = true, .place = {0, 1}},
      {.id = "consolee242.hfFreq", .name = "Freq", .longName = "Highs - frequency", .laneName = "HF Freq",
       .unit = Unit::Hz, .value = hfHz, .place = {1, 1}},
      {.id = "consolee242.hfBell", .name = "BELL", .longName = "Highs: bell instead of shelf",
       .laneName = "HF Bell", .unit = Unit::None, .def = 0.0f, .isSwitch = true, .place = {2, 1}},
      {.id = "consolee242.hmfGain", .name = "HMF", .longName = "High mids", .laneName = "HMF",
       .value = gainDb<kHmfGain>, .centered = true, .place = {0, 2}},
      {.id = "consolee242.hmfFreq", .name = "Freq", .longName = "High mids - frequency", .laneName = "HMF Freq",
       .unit = Unit::Hz, .value = [](double p) { return midHz(kHmf, p); }, .place = {1, 2}},
      {.id = "consolee242.hmfQ", .name = "Q", .longName = "High mids - Q", .laneName = "HMF Q",
       .unit = Unit::Q, .value = [](double p) { return midQ(kHmf, p); }, .place = {2, 2}},
      {.id = "consolee242.lmfGain", .name = "LMF", .longName = "Low mids", .laneName = "LMF",
       .value = gainDb<kLmfGain>, .centered = true, .place = {0, 3}},
      {.id = "consolee242.lmfFreq", .name = "Freq", .longName = "Low mids - frequency", .laneName = "LMF Freq",
       .unit = Unit::Hz, .value = [](double p) { return midHz(kLmf, p); }, .place = {1, 3}},
      {.id = "consolee242.lmfQ", .name = "Q", .longName = "Low mids - Q", .laneName = "LMF Q",
       .unit = Unit::Q, .value = [](double p) { return midQ(kLmf, p); }, .place = {2, 3}},
      {.id = "consolee242.lfGain", .name = "LF", .longName = "Lows (LF)", .laneName = "LF", .value = gainDb<kLfGain>,
       .centered = true, .place = {0, 4}},
      {.id = "consolee242.lfFreq", .name = "Freq", .longName = "Lows - frequency", .laneName = "LF Freq",
       .unit = Unit::Hz, .value = lfHz, .place = {1, 4}},
      {.id = "consolee242.lfBell", .name = "BELL", .longName = "Lows: bell instead of shelf",
       .laneName = "LF Bell", .unit = Unit::None, .def = 0.0f, .isSwitch = true, .place = {2, 4}},
  };
  m.bands = {
      {.name = "Trim", .shape = Band::Shape::Level, .gain = kTrim, .fixedHz = 20.0},
      {.name = "HP", .shape = Band::Shape::LowCut, .freq = kHp},
      {.name = "LF", .shape = Band::Shape::LowShelf, .gain = kLfGain, .freq = kLfFreq, .alternate = kLfBell},
      {.name = "LMF", .gain = kLmfGain, .freq = kLmfFreq, .width = kLmfQ},
      {.name = "HMF", .gain = kHmfGain, .freq = kHmfFreq, .width = kHmfQ},
      {.name = "HF", .shape = Band::Shape::HighShelf, .gain = kHfGain, .freq = kHfFreq, .alternate = kHfBell},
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

const Model& consoleE242Model();
const Model& consoleE242Model() {
  static const Model model = describe();
  return model;
}

}
