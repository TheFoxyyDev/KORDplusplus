#include "analogpack/eq/EqModel.h"
#include "analogpack/eq/parts/ConsoleParts.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

namespace analogpack::channeleq {
namespace {
using namespace parts;
using parts::console::GainScale;
using parts::console::kTau;
using parts::console::remaining;

enum : int { kTrim, kHp, kLp, kFilter, kHiGain, kHiFreq, kHiMidGain, kHiMidFreq, kLoMidGain, kLoMidFreq, kLoGain,
             kLoFreq, kLoBell, kCount };

constexpr OpAmp kAmp = ha4741();
constexpr double kSupply = 18.0 - 0.005 * 100.0;

constexpr double kTrimLoad = 12.4e3;
constexpr double kMakeup = 3.176;

constexpr double kBandLoad = 1.0 / (1.0 / 10e3 + 1.0 / 5330.0);

struct Tone {
  double series, parallel;
};
constexpr Tone kLow = {120e-9, 56e-9}, kLoMid = {22e-9, 12e-9}, kHiMid = {12e-9, 5.6e-9}, kHigh = {5.6e-9, 2.7e-9};

double toneOhms(double freq) { return 2.4e3 + 50e3 * remaining(freq); }
double filterOhms(double freq) { return 390.0 + 50e3 * remaining(freq); }

void band(AnalogNet& net, const Tone& tone, double gain, double freq, bool shelf, bool switched) {
  const int in = net.input(0.1), minus = net.node(), plus = net.node(), out = net.opamp(plus, minus, kAmp, kSupply);
  net.r(in, minus, 10e3);
  net.r(minus, out, 10e3);
  net.c(minus, out, 100e-12);
  const int a = net.node(), b = net.node(), wiper = net.node();
  net.r(in, a, 330.0);
  net.r(out, b, 330.0);
  net.pot(a, wiper, b, 10e3, gain);
  net.r(wiper, kGround, 9.1e3);
  const int driven = net.follower(wiper, kAmp, kSupply), joint = net.node();
  net.c(driven, joint, tone.series);
  if (switched) {
    const int load = net.node();
    net.closed(driven, joint, shelf);
    net.r(wiper, load, 3e3);
    net.closed(load, kGround, shelf);
  }
  const double ohms = toneOhms(freq);
  net.r(joint, plus, ohms);
  net.r(plus, kGround, ohms);
  net.c(plus, kGround, tone.parallel);
  net.r(out, kGround, kBandLoad);
  net.output(out);
}

bool build(int stage, const double* p, AnalogNet& net) {
  switch (stage) {
    case 0: {
      const int in = net.input(50.0), hot = net.node(), plus = net.node(), cold = net.node(), minus = net.node();
      net.r(in, hot, 4.99e3);
      net.c(hot, plus, 100e-6);
      net.r(plus, kGround, 1.58e3);
      net.c(plus, kGround, 470e-12);
      net.r(kGround, cold, 4.99e3);
      net.c(cold, minus, 100e-6);
      const int out = net.opamp(plus, minus, kAmp, kSupply);
      net.r(minus, out, 1.58e3);
      net.c(minus, out, 470e-12);
      net.r(out, kGround, 3.5e3);
      net.output(out);
      return true;
    }
    case 1: {
      const int in = net.input(0.1), top = net.node(), bottom = net.node(), wiper = net.node(), minus = net.node();
      net.r(in, top, 100.0 + 30.0);
      net.r(top, bottom, 3.9e3);
      net.pot(bottom, wiper, top, 10e3, p[kTrim]);
      net.r(bottom, kGround, 1e3);
      net.r(wiper, kGround, kTrimLoad);
      const int out = net.opamp(wiper, minus, kAmp, kSupply), pin = net.node(), foot = net.node();
      net.c(minus, out, 100e-12);
      net.r(out, pin, 100.0);
      net.r(pin, minus, 10e3);
      net.r(minus, foot, 10e3);
      net.c(foot, kGround, 10e-6);
      net.r(pin, kGround, kBandLoad);
      net.output(pin);
      return true;
    }
    case 2: {
      if (p[kFilter] < 0.5) return false;
      const int in = net.input(0.1), half = net.node();
      net.r(in, half, 10e3);
      net.r(half, kGround, 10e3);
      const int source = net.follower(half, kAmp, kSupply), a = net.node(), plus = net.node(), minus = net.node();
      const double ohms = filterOhms(p[kHp]);
      net.c(source, a, 100e-9);
      net.c(a, plus, 100e-9);
      net.r(plus, kGround, ohms);
      const int out = net.opamp(plus, minus, kAmp, kSupply);
      net.r(a, out, ohms);
      net.r(minus, kGround, 10e3);
      net.r(minus, out, 10e3);
      net.c(minus, out, 100e-12);
      net.output(out);
      return true;
    }
    case 3: {
      if (p[kFilter] < 0.5) return false;
      const int in = net.input(0.1), a = net.node(), plus = net.node();
      const double ohms = filterOhms(p[kLp]);
      net.r(in, a, ohms);
      net.r(a, plus, ohms);
      net.c(plus, kGround, 12e-9);
      const int out = net.follower(plus, kAmp, kSupply);
      net.c(a, out, 47e-9);
      net.r(out, kGround, kBandLoad);
      net.output(out);
      return true;
    }
    case 4: band(net, kLow, p[kLoGain], p[kLoFreq], p[kLoBell] < 0.5, true); return true;
    case 5: band(net, kLoMid, p[kLoMidGain], p[kLoMidFreq], false, false); return true;
    case 6: band(net, kHiMid, p[kHiMidGain], p[kHiMidFreq], false, false); return true;
    default: band(net, kHigh, p[kHiGain], p[kHiFreq], false, false); return true;
  }
}

std::uint32_t uses(int stage) {
  const auto bits = [](auto... c) { return ((1u << c) | ...); };
  switch (stage) {
    case 0: return 0;
    case 1: return bits(kTrim);
    case 2: return bits(kFilter, kHp);
    case 3: return bits(kFilter, kLp);
    case 4: return bits(kLoGain, kLoFreq, kLoBell);
    case 5: return bits(kLoMidGain, kLoMidFreq);
    case 6: return bits(kHiMidGain, kHiMidFreq);
    default: return bits(kHiGain, kHiFreq);
  }
}

constexpr NetCircuit kCircuit = {.stages = 8, .controls = kCount, .build = build, .uses = uses,
                                 .switches = (1u << kFilter) | (1u << kLoBell), .gain = kMakeup};

std::vector<float> restPositions() {
  std::vector<float> p(kCount, 0.5f);
  p[kHp] = 0.0f;
  p[kLp] = 1.0f;
  p[kFilter] = p[kLoBell] = 0.0f;
  return p;
}
template <int control>
double gainDb(double position) {
  static const GainScale scale(kCircuit, restPositions(), control);
  return scale(position);
}
template <const Tone& tone>
double toneHz(double p) { return 1.0 / (kTau * std::sqrt(tone.series * tone.parallel) * toneOhms(p)); }
double hpHz(double p) { return 1.0 / (kTau * 100e-9 * filterOhms(p)); }
double lpHz(double p) { return 1.0 / (kTau * std::sqrt(47e-9 * 12e-9) * filterOhms(p)); }

Model describe() {
  const auto gain = [](const char* id, const char* name, const char* longName, double (*value)(double), float row) {
    return Control{.id = id, .name = name, .longName = longName, .laneName = name, .value = value, .centered = true,
                   .place = {0.0f, row}};
  };
  const auto freq = [](const char* id, const char* longName, const char* lane, double (*value)(double), float row) {
    return Control{.id = id, .name = "Freq", .longName = longName, .laneName = lane, .unit = Unit::Hz, .value = value,
                   .place = {1.0f, row}};
  };
  Model m;
  m.id = "console32";
  m.name = "Console 32";
  m.shortName = "K32";
  m.about = "1970s US console: four bands, more gain = narrower, HP/LP";
  m.neutralDb = 0.9;
  m.controls = {
      gain("console32.trim", "Trim", "Trim (line input)", gainDb<kTrim>, 0.0f),
      {.id = "console32.hp", .name = "HP", .longName = "High-pass, 12 dB/octave", .laneName = "HP",
       .unit = Unit::Hz, .value = hpHz, .def = 0.0f, .place = {1, 0}},
      {.id = "console32.lp", .name = "LP", .longName = "Low-pass, 12 dB/octave", .laneName = "LP",
       .unit = Unit::Hz, .value = lpHz, .def = 1.0f, .place = {2, 0}},
      {.id = "console32.filter", .name = "FLTR", .longName = "High-pass and low-pass on", .laneName = "Filter",
       .unit = Unit::None, .def = 0.0f, .isSwitch = true, .place = {2, 1}},
      gain("console32.hiGain", "Hi", "High band - gain", gainDb<kHiGain>, 1.0f),
      freq("console32.hiFreq", "Highs - frequency", "Hi Freq", toneHz<kHigh>, 1.0f),
      gain("console32.hiMidGain", "Hi Mid", "High mids", gainDb<kHiMidGain>, 2.0f),
      freq("console32.hiMidFreq", "High mids - frequency", "Hi Mid Freq", toneHz<kHiMid>, 2.0f),
      gain("console32.loMidGain", "Lo Mid", "Low mids", gainDb<kLoMidGain>, 3.0f),
      freq("console32.loMidFreq", "Low mids - frequency", "Lo Mid Freq", toneHz<kLoMid>, 3.0f),
      gain("console32.loGain", "Lo", "Low band - gain", gainDb<kLoGain>, 4.0f),
      freq("console32.loFreq", "Lows - frequency", "Lo Freq", toneHz<kLow>, 4.0f),
      {.id = "console32.loBell", .name = "BELL", .longName = "Lows: bell instead of shelf",
       .laneName = "Lo Bell", .unit = Unit::None, .def = 0.0f, .isSwitch = true, .place = {2, 4}},
  };
  m.bands = {
      {.name = "Trim", .shape = Band::Shape::Level, .gain = kTrim, .fixedHz = 20.0},
      {.name = "HP", .shape = Band::Shape::LowCut, .freq = kHp, .enable = kFilter},
      {.name = "Lo", .shape = Band::Shape::LowShelf, .gain = kLoGain, .freq = kLoFreq, .alternate = kLoBell},
      {.name = "Lo Mid", .gain = kLoMidGain, .freq = kLoMidFreq},
      {.name = "Hi Mid", .gain = kHiMidGain, .freq = kHiMidFreq},
      {.name = "Hi", .gain = kHiGain, .freq = kHiFreq},
      {.name = "LP", .shape = Band::Shape::HighCut, .freq = kLp, .enable = kFilter},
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

const Model& console32Model();
const Model& console32Model() {
  static const Model model = describe();
  return model;
}

}
