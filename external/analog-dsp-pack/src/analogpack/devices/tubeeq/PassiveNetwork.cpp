#include "analogpack/devices/tubeeq/PassiveNetwork.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace analogpack::tubeeq {
namespace {
enum Node { kIn, kW, kA, kB, kN2, kP, kQ, kM, kOut, kNodes };
constexpr int kGnd = -1;

constexpr double kSourceOhm = 600.0;
constexpr double kTermOhm = 620.0;
constexpr double kLoadOhm = 100e3;
constexpr double kMinOhm = 1.0;
constexpr double kDcrPerHenry = 1000.0;

constexpr int kLowHz[kLowFreqCount] = {20, 30, 60, 100};
constexpr int kHighKhz[kHighFreqCount] = {3, 4, 5, 8, 10, 12, 16};
constexpr int kHighAttenKhz[kHighAttenFreqCount] = {5, 10, 20};

constexpr double kHighC[kHighFreqCount] = {0.018e-6, 0.018e-6, 0.015e-6, 0.0082e-6, 0.0082e-6, 0.0056e-6, 0.0033e-6};
constexpr double kHighL[kHighFreqCount] = {150e-3, 82e-3, 68e-3, 47e-3, 33e-3, 33e-3, 27e-3};

constexpr double kLowCutFixed = 0.012e-6;
constexpr double kLowCutExtra[kLowFreqCount] = {0.058e-6, 0.027e-6, 0.0082e-6, 0.0};
constexpr double kLowBoostFixed = 0.33e-6;
constexpr double kLowBoostExtra[kLowFreqCount] = {1.5e-6, 0.82e-6, 0.22e-6, 0.0};

constexpr double kHighAttenFixed = 0.068e-6;
constexpr double kHighAttenExtra[kHighAttenFreqCount] = {0.22e-6, 0.068e-6, 0.0};

struct Element {
  enum Kind { kR, kC, kL } kind;
  int a, b;
  double value;
  double warpHz;
  bool bell = false;
};

constexpr int kElements = 16;
using Netlist = std::array<Element, kElements>;

int clampIndex(int i, int count) { return std::clamp(i, 0, count - 1); }

Netlist build(const Controls& c) {
  const int lf = clampIndex(c.lowFreq, kLowFreqCount);
  const int hf = clampIndex(c.highFreq, kHighFreqCount);
  const int ha = clampIndex(c.highAttenFreq, kHighAttenFreqCount);
  const double hb = std::clamp(c.highBoost, 0.0, 1.0);
  const double hc = std::clamp(c.highAtten, 0.0, 1.0);
  const double bw = std::clamp(c.bandwidth, 0.0, 1.0);
  const double l = kHighL[hf], cap = kHighC[hf];
  const double resonance = 1.0 / (2.0 * std::numbers::pi * std::sqrt(l * cap));
  const double attenHz = 1000.0 * kHighAttenKhz[ha];
  return {{
      {Element::kR, kIn, kGnd, kTermOhm, 0.0},

      {Element::kR, kIn, kW, 10e3 * (1.0 - hb), 0.0},
      {Element::kR, kW, kN2, 10e3 * hb, 0.0},
      {Element::kC, kW, kA, cap, resonance, true},
      {Element::kL, kA, kB, l, resonance, true},
      {Element::kR, kB, kN2, 2.5e3 * bw + kDcrPerHenry * l, 0.0},

      {Element::kR, kN2, kOut, 100e3 * audioTaper(c.lowAtten) + 1e3, 0.0},
      {Element::kC, kN2, kOut, kLowCutFixed + kLowCutExtra[lf], 0.0},

      {Element::kR, kN2, kP, 1e3 * (1.0 - hc), 0.0},
      {Element::kR, kP, kM, 1e3 * hc, 0.0},
      {Element::kR, kP, kQ, 75.0, 0.0},
      {Element::kC, kQ, kM, kHighAttenFixed + kHighAttenExtra[ha], attenHz},

      {Element::kR, kM, kGnd, 10e3 * audioTaper(c.lowBoost), 0.0},
      {Element::kC, kM, kGnd, kLowBoostFixed + kLowBoostExtra[lf], 0.0},
      {Element::kR, kM, kOut, 10e3, 0.0},
      {Element::kR, kOut, kGnd, kLoadOhm, 0.0},
  }};
}

double resistance(double ohm) { return std::max(ohm, kMinOhm); }

template <class T>
using Matrix = std::array<std::array<T, kNodes>, kNodes>;
template <class T, std::size_t M>
using Columns = std::array<std::array<T, kNodes>, M>;

template <class T>
void stamp(Matrix<T>& y, int a, int b, T g) {
  if (a >= 0) y[static_cast<std::size_t>(a)][static_cast<std::size_t>(a)] += g;
  if (b >= 0) y[static_cast<std::size_t>(b)][static_cast<std::size_t>(b)] += g;
  if (a >= 0 && b >= 0) {
    y[static_cast<std::size_t>(a)][static_cast<std::size_t>(b)] -= g;
    y[static_cast<std::size_t>(b)][static_cast<std::size_t>(a)] -= g;
  }
}

template <class T, std::size_t M>
void solve(Matrix<T> a, Columns<T, M>& rhs) {
  constexpr std::size_t n = kNodes;
  for (std::size_t col = 0; col < n; ++col) {
    std::size_t pivot = col;
    for (std::size_t r = col + 1; r < n; ++r)
      if (std::abs(a[r][col]) > std::abs(a[pivot][col])) pivot = r;
    if (pivot != col) {
      std::swap(a[pivot], a[col]);
      for (auto& b : rhs) std::swap(b[pivot], b[col]);
    }
    const T inv = T(1) / a[col][col];
    for (std::size_t r = col + 1; r < n; ++r) {
      const T f = a[r][col] * inv;
      if (f == T(0)) continue;
      for (std::size_t c = col; c < n; ++c) a[r][c] -= f * a[col][c];
      for (auto& b : rhs) b[r] -= f * b[col];
    }
  }
  for (auto& b : rhs)
    for (std::size_t r = n; r-- > 0;) {
      T sum = b[r];
      for (std::size_t c = r + 1; c < n; ++c) sum -= a[r][c] * b[c];
      b[r] = sum / a[r][r];
    }
}

double nodeValue(const std::array<double, kNodes>& v, int node) {
  return node >= 0 ? v[static_cast<std::size_t>(node)] : 0.0;
}

}

int lowFreqHz(int index) { return kLowHz[clampIndex(index, kLowFreqCount)]; }
int highFreqKhz(int index) { return kHighKhz[clampIndex(index, kHighFreqCount)]; }
int highAttenFreqKhz(int index) { return kHighAttenKhz[clampIndex(index, kHighAttenFreqCount)]; }

double audioTaper(double position) {
  constexpr double kBase = 81.0;
  const double x = std::clamp(position, 0.0, 1.0);
  return (std::pow(kBase, x) - 1.0) / (kBase - 1.0);
}

void PassiveNetwork::configure(const Controls& controls) {
  controls_ = controls;
  const Netlist net = build(controls);
  const double fs = sampleRate_;
  Matrix<double> g{};
  Columns<double, 1 + kReactive> rhs{};
  stamp(g, kIn, kGnd, 1.0 / kSourceOhm);
  rhs[0][kIn] = 1.0 / kSourceOhm;
  std::array<int, kReactive> a{}, b{};
  int k = 0;
  for (const Element& e : net) {
    if (e.kind == Element::kR) {
      stamp(g, e.a, e.b, 1.0 / resistance(e.value));
      continue;
    }

    double alpha = 2.0 * fs;
    if (e.warpHz > 0.0) {
      const double w = 2.0 * std::numbers::pi * std::min(e.warpHz, 0.45 * fs);
      alpha = w / std::tan(w / (2.0 * fs));
    }

    double value = e.value;
    if (e.bell) {
      const double w0 = 2.0 * std::numbers::pi * std::min(e.warpHz, 0.45 * fs) / fs;
      const double q = std::sin(w0) / w0;
      value = e.kind == Element::kL ? value * q : value / q;
    }
    const auto ki = static_cast<std::size_t>(k);
    const bool ind = e.kind == Element::kL;
    g_[ki] = ind ? 1.0 / (alpha * value) : alpha * value;
    inductor_[ki] = ind;
    a[ki] = e.a;
    b[ki] = e.b;
    stamp(g, e.a, e.b, g_[ki]);

    const double sign = ind ? -1.0 : 1.0;
    if (e.a >= 0) rhs[1 + ki][static_cast<std::size_t>(e.a)] = sign;
    if (e.b >= 0) rhs[1 + ki][static_cast<std::size_t>(e.b)] = -sign;
    ++k;
  }
  solve(g, rhs);

  d_ = rhs[0][kOut];
  for (std::size_t j = 0; j < kReactive; ++j) c_[j] = rhs[1 + j][kOut];
  for (std::size_t r = 0; r < kReactive; ++r) {
    auto kv = [&](std::size_t col) { return nodeValue(rhs[col], a[r]) - nodeValue(rhs[col], b[r]); };
    b_[r] = 2.0 * g_[r] * kv(0);
    for (std::size_t j = 0; j < kReactive; ++j)
      a_[r * kReactive + j] = 2.0 * g_[r] * kv(1 + j) + (j == r ? (inductor_[r] ? 1.0 : -1.0) : 0.0);
  }
}

double PassiveNetwork::process(NetworkState& s, double x) const {
  const double* j = s.j.data();
  double y = d_ * x;
  for (std::size_t k = 0; k < kReactive; ++k) y += c_[k] * j[k];
  std::array<double, kReactive> next;
  for (std::size_t r = 0; r < kReactive; ++r) {
    const double* row = a_.data() + r * kReactive;
    next[r] = b_[r] * x + row[0] * j[0] + row[1] * j[1] + row[2] * j[2] + row[3] * j[3] + row[4] * j[4];
  }
  s.j = next;
  return y;
}

std::complex<double> PassiveNetwork::analogResponse(const Controls& controls, double hz) {
  using C = std::complex<double>;
  const C s{0.0, 2.0 * std::numbers::pi * std::max(hz, 1e-3)};
  Matrix<C> y{};
  Columns<C, 1> rhs{};
  stamp(y, kIn, kGnd, C{1.0 / kSourceOhm});
  rhs[0][kIn] = 1.0 / kSourceOhm;
  for (const Element& e : build(controls)) {
    switch (e.kind) {
      case Element::kR: stamp(y, e.a, e.b, C{1.0 / resistance(e.value)}); break;
      case Element::kC: stamp(y, e.a, e.b, s * e.value); break;
      case Element::kL: stamp(y, e.a, e.b, C{1.0} / (s * e.value)); break;
    }
  }
  solve(y, rhs);
  return rhs[0][kOut];
}

double PassiveNetwork::flatGain() {
  static const double gain = std::abs(analogResponse(Controls{}, 1000.0));
  return gain;
}

}
