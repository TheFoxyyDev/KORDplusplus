#pragma once

#include "analogpack/eq/EqModel.h"
#include "analogpack/eq/parts/NetKernel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

namespace analogpack::channeleq::parts::console {
inline constexpr double kTau = 6.283185307179586;

inline double logTaper(double x) {
  constexpr double kBase = 32.1;
  return (std::pow(kBase, std::clamp(x, 0.0, 1.0)) - 1.0) / (kBase - 1.0);
}

inline double remaining(double x) { return logTaper(1.0 - x); }

inline constexpr double kOffZone = 0.03;
inline double beyondOff(double x) { return std::clamp((x - kOffZone) / (1.0 - kOffZone), 0.0, 1.0); }

inline constexpr double kLineLoss = 19.1 / 30.1;
inline constexpr double kTrimPreset = 5.0e3;
inline void lineInput(AnalogNet& net, double trim, double load) {
  constexpr OpAmp type = ne5534(22.0);
  const int in = net.input(50.0), coupled = net.node(), minus2 = net.node();
  net.c(in, coupled, 3.3e-6);
  net.r(coupled, minus2, 30.1e3);
  const int out2 = net.opamp(kGround, minus2, type, 18.0);
  net.r(minus2, out2, 19.1e3);
  net.c(minus2, out2, 33e-12);
  const int a = net.node(), low = net.node(), wiper = net.node(), high = net.node(), minus3 = net.node();
  net.c(out2, a, 100e-6);
  net.r(a, low, 2.21e3);
  net.r(low, kGround, 5.1e3 + kTrimPreset);
  net.r(a, wiper, 47e3);
  net.pot(low, wiper, high, 25e3, 1.0 - trim);
  net.c(wiper, minus3, 10e-6);
  const int out3 = net.opamp(kGround, minus3, type, 18.0);
  net.r(high, out3, 2e3);
  net.r(minus3, out3, 100e3);
  net.r(out3, kGround, load);
  net.output(out3);
}

inline int gainPot(AnalogNet& net, int in, int out, double gain) {
  const int a = net.node(), b = net.node(), tap = net.node(), wiper = net.node();
  net.r(in, a, 1e3);
  net.r(out, b, 1e3);
  net.r(tap, kGround, 4.7e3);
  net.pot(a, wiper, b, tap, 25e3, 1.0 - gain);
  net.r(wiper, kGround, 1.8e3);
  return wiper;
}

struct Mid {
  double series, parallel;
  double farads;
  double preset;
};
inline double midRatio(const Mid& mid, double q) {
  const double t = logTaper(q), ladder = 1.0 / (1.0 / 1.8e3 + 1.0 / 10e3);
  return (470.0 + ladder * (1.0 - t)) / (470.0 + ladder + 910.0 + mid.preset);
}
inline int midBand(AnalogNet& net, const Mid& mid, int wiper, double freq, double q, double supply) {
  constexpr OpAmp type = ne5534(22.0);
  const double pot = 50e3 * remaining(freq), t = logTaper(q);
  const int s = net.node(), minus = net.node(), plus = net.node(), after = net.node();
  net.r(wiper, s, mid.series + pot);
  net.c(s, minus, mid.farads);
  const int out = net.opamp(plus, minus, type, supply);
  net.r(minus, out, mid.parallel + pot);
  net.c(minus, out, mid.farads);
  net.c(out, after, 100e-6);
  const int top = net.node(), bottom = net.node();
  net.r(after, top, 910.0 + mid.preset);
  net.r(top, bottom, 1.8e3);
  net.pot(top, plus, bottom, 10e3, t);
  net.r(plus, kGround, 100e3);
  net.r(bottom, kGround, 470.0);
  const int minus2 = net.node(), out2 = net.opamp(kGround, minus2, type, supply);
  net.r(after, minus2, 750.0);
  net.r(minus2, out2, 750.0 + std::max(1.0, 10e3 * t));
  return out2;
}
inline double midHz(const Mid& mid, double freq) {
  const double pot = 50e3 * remaining(freq);
  return 1.0 / (kTau * mid.farads * std::sqrt((mid.series + pot) * (mid.parallel + pot)));
}
inline double midQ(const Mid& mid, double q) {
  const double pot = 50e3 * remaining(0.5), k = midRatio(mid, q), ratio = (mid.series + pot) / (mid.parallel + pot);
  return (1.0 - k) * std::sqrt(ratio) / ((1.0 - k) * (ratio + 1.0) - k);
}

class GainScale {
public:
  GainScale(const NetCircuit& circuit, const std::vector<float>& neutral, int control) {
    constexpr int kPoints = 41;
    std::array<double, kPoints> hz{}, db{}, flat{};
    for (int i = 0; i < kPoints; ++i) hz[static_cast<std::size_t>(i)] = 20.0 * std::pow(1000.0, i / (kPoints - 1.0));
    auto response = std::make_unique<NetResponse>(circuit);
    (*response)(neutral.data(), hz.data(), kPoints, flat.data());
    std::vector<float> p = neutral;
    for (std::size_t n = 0; n < db_.size(); ++n) {
      p[static_cast<std::size_t>(control)] = static_cast<float>(n) / static_cast<float>(db_.size() - 1);
      (*response)(p.data(), hz.data(), kPoints, db.data());
      double best = 0.0;
      for (std::size_t i = 0; i < db.size(); ++i)
        if (std::fabs(db[i] - flat[i]) > std::fabs(best)) best = db[i] - flat[i];
      db_[n] = best;
    }
  }
  double operator()(double position) const {
    const double at = std::clamp(position, 0.0, 1.0) * static_cast<double>(db_.size() - 1);
    const std::size_t i = std::min(static_cast<std::size_t>(at), db_.size() - 2);
    return db_[i] + (at - static_cast<double>(i)) * (db_[i + 1] - db_[i]);
  }

private:
  std::array<double, 65> db_{};
};

class ShelfScale {
public:
  ShelfScale(const NetCircuit& circuit, const std::vector<float>& neutral, int gain, int freq, bool high) {
    auto response = std::make_unique<NetResponse>(circuit);
    std::vector<float> p = neutral;
    p[static_cast<std::size_t>(gain)] = 1.0f;
    for (std::size_t n = 0; n < octaves_.size(); ++n) {
      p[static_cast<std::size_t>(freq)] = static_cast<float>(n) / static_cast<float>(octaves_.size() - 1);
      constexpr int kPoints = 200;
      std::array<double, kPoints> hz{}, db{};
      for (int i = 0; i < kPoints; ++i) {
        const double x = i / (kPoints - 1.0);
        hz[static_cast<std::size_t>(i)] = 10.0 * std::pow(1e4, high ? 1.0 - x : x);
      }
      (*response)(p.data(), hz.data(), kPoints, db.data());
      const std::size_t top = static_cast<std::size_t>(std::max_element(db.begin(), db.end()) - db.begin());
      std::size_t i = top;
      while (i + 2 < db.size() && db[i + 1] > db[top] - 3.0) ++i;
      const double part = (db[i] - (db[top] - 3.0)) / (db[i] - db[i + 1]);
      octaves_[n] = std::log2(hz[i]) + part * (std::log2(hz[i + 1]) - std::log2(hz[i]));
    }
  }
  double operator()(double position) const {
    const double at = std::clamp(position, 0.0, 1.0) * static_cast<double>(octaves_.size() - 1);
    const std::size_t i = std::min(static_cast<std::size_t>(at), octaves_.size() - 2);
    return std::exp2(octaves_[i] + (at - static_cast<double>(i)) * (octaves_[i + 1] - octaves_[i]));
  }

private:
  std::array<double, 33> octaves_{};
};

inline std::string filterText(double hz) {
  if (hz <= 0.0 || hz >= kOffHz) return "off";
  char text[32];
  if (hz < 1000.0) std::snprintf(text, sizeof(text), "%.0f Hz", hz);
  else std::snprintf(text, sizeof(text), "%.2f kHz", hz / 1000.0);
  return text;
}

inline bool parseFilter(const std::string& text, double (*value)(double), double offAt, double& position) {
  if (text == "off") {
    position = offAt;
    return true;
  }
  std::string t = text;
  std::replace(t.begin(), t.end(), ',', '.');
  char* end = nullptr;
  double hz = std::strtod(t.c_str(), &end);
  if (end == t.c_str() || !(hz > 0.0)) return false;
  while (*end == ' ') ++end;
  if (*end == 'k' || *end == 'K') hz *= 1000.0;
  double low = 0.0, high = 1.0;
  for (int i = 0; i < 40; ++i) (value(0.5 * (low + high)) < hz ? low : high) = 0.5 * (low + high);
  position = 0.5 * (low + high);
  return true;
}

}
