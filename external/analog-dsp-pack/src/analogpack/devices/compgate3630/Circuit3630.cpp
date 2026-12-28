#include "analogpack/devices/compgate3630/Circuit3630.h"

#include "analogpack/core/FastMath.h"

#include <algorithm>
#include <cmath>

namespace analogpack::c3630 {
namespace {
constexpr double kSupply = 15.0;
constexpr double kRail = 13.5;

constexpr double kThermalV = 0.02585;
constexpr double kTimingCurrent = 14.4e-6;
constexpr double kRmsCap = 22e-6;
constexpr double kPeakCap = 0.1e-6;
constexpr double kDetVoltsPerDb = 0.006;
constexpr double kDetRefDbu = -27.0;

constexpr double kR16 = 20e3, kR17 = 3e3, kR18 = 100e3;
constexpr double kR1 = 6.8e3, kR119 = 10e3, kR74 = 6.2e3;
constexpr double kR83 = 1e3;
constexpr double kDiodeIs = 2.52e-9;
constexpr double kDiodeNVt = 1.752 * kThermalV;
constexpr double kR213 = 470.0, kR120 = 1e3;
constexpr double kGainU2a = 1.0 + 2.2e3 / 1e3;

constexpr double kR19 = 470.0, kR121 = 1e6, kC39 = 0.047e-6;
constexpr double kR78 = 30e3, kR122 = 2e6, kC40 = 0.47e-6;
constexpr double kR82 = 1e6;
constexpr double kC71 = 0.047e-6, kR76 = 1.5e3, kR75 = 3e3;
constexpr double kBiasV = kSupply * 150.0 / (10e3 + 150.0);
constexpr double kBiasR = 10e3 * 150.0 / (10e3 + 150.0);
constexpr double kPullUpR = kR76 + kR75 + kBiasR;
constexpr double kR77 = 100e3, kC37 = 0.22e-6;
constexpr double kR80 = 620.0, kC38 = 0.047e-6;

constexpr double kR79 = 33.0;
constexpr double kR81 = 3.3e3, kR123 = 10e3;
constexpr double kR30 = 560.0, kR32 = 1e3, kC19 = 1e-6;
constexpr double kVcaVoltsPerDb = 0.0061;

constexpr double kR23 = 20e3, kC16 = 10e-6, kR22 = 22e3;

constexpr double kR39 = 4.7e3, kC24 = 1e-6, kR37 = 100e3;
constexpr double kC44Tau = 20e3 * 0.1e-6;
constexpr double kR85 = 10e3, kR86 = 100.0, kR124 = 10e3, kR84 = 8.2e3, kR88 = 18e3;
constexpr double kOutOpen = 10.0, kOutClosed = -15.0;
constexpr double kR93 = 4.7e3, kR89 = 1e6, kC45 = 0.1e-6, kDiodeDrop = 0.6;
constexpr double kR33 = 270.0, kC20 = 1e-6, kQ1Sat = 0.7;
constexpr double kRateTh = 30e3 * 10e3 / 40e3;
constexpr double kRateTarget = -kSupply * 30e3 / (30e3 + 10e3);
constexpr double kR125 = 1e6;

double alphaFor(double tau, double dt) { return tau > 0.0 ? 1.0 - std::exp(-dt / tau) : 1.0; }

double thresholdWiper(double knob) {
  const double x = std::clamp(knob, 0.0, 1.0);
  const double ra = kR1 + kR119 * x;
  const double rb = kR74 + kR119 * (1.0 - x);
  return (kSupply / ra - kSupply / rb) / (1.0 / ra + 1.0 / rb + 1.0 / kR18);
}

double gateComparatorRef(double knob, double outV) {
  const double gA = 1.0 / kR85 + 1.0 / kR86 + 1.0 / kR124;
  const double gB = 1.0 / kR84 + 1.0 / kR88 + 1.0 / kR124;
  const double iA = kSupply / kR85;
  const double iB = -kSupply / kR84 + outV / kR88;

  const double k = 1.0 / kR124;
  const double vb = (iB + iA * k / gA) / (gB - k * k / gA);
  const double va = (iA + vb * k) / gA;
  const double t = audioTaper(std::clamp(knob, 0.0, 1.0));
  return va + (vb - va) * t;
}

void ratioNetwork(double knob, double& z, double& k) {
  const double p = std::clamp(knob, 0.0, 1.0);
  const double ru = kR120 * (1.0 - p);
  const double rl = kR120 * p;
  const double par = ru <= 0.0 ? 0.0 : kR213 * ru / (kR213 + ru);
  z = std::max(1e-3, par + rl);
  k = rl / z;
}

double rmsTau(bool peak) { return kThermalV * (peak ? kPeakCap : kRmsCap) / kTimingCurrent; }

}

double audioTaper(double x) {
  x = std::clamp(x, 0.0, 1.0);
  return (std::pow(81.0, x) - 1.0) / 80.0;
}

double rail(double v) {
  const double a = std::fabs(v), k = 0.9 * kRail;
  if (a <= k) return v;
  const double y = k + 0.1 * kRail * std::tanh((a - k) / (0.1 * kRail));
  return v < 0.0 ? -y : y;
}

Derived derive(const Knobs& k, double sampleRate) {
  Derived d;
  d.fs = sampleRate > 0.0 ? sampleRate : 96000.0;
  d.dt = 1.0 / d.fs;
  d.peak = k.peak;
  d.soft = k.softKnee;
  d.bypass = k.bypass;
  d.rmsAlpha = alphaFor(rmsTau(k.peak), d.dt);
  d.vThresh = -kR16 * thresholdWiper(k.threshold) / kR18;
  ratioNetwork(k.ratio, d.zLoad, d.kRatio);
  d.aAttack = alphaFor((kR19 + kR121 * audioTaper(k.attack)) * kC39, d.dt);
  d.aRelease = alphaFor((kR78 + kR122 * audioTaper(k.release)) * kC40, d.dt);
  d.aR82 = alphaFor(kR82 * kC40, d.dt);
  d.aPullUp = alphaFor(kPullUpR * kC71, d.dt);
  d.aC37 = alphaFor(kR77 * kC37, d.dt);
  d.aC38 = alphaFor(kR80 * kC38, d.dt);
  d.aCouple = alphaFor(kR23 * kC16, d.dt);

  const double g = std::clamp(k.gain, 0.0, 1.0);
  d.gainV = -kSupply + 2.0 * kSupply * g;
  d.gainR = kR123 * g * (1.0 - g) + kR81;
  d.ecDen = 1.0 / kR79 + 1.0 / kR80 + 1.0 / d.gainR + 1.0 / kR30;

  d.aHp = alphaFor(kR39 * kC24, d.dt);
  d.aC44 = alphaFor(kC44Tau, d.dt);
  d.v7[0] = gateComparatorRef(k.gateThreshold, kOutClosed);
  d.v7[1] = gateComparatorRef(k.gateThreshold, kOutOpen);
  const double g1 = 1.0 / kR93, g2 = 1.0 / kR89;
  d.vC45Open = ((kOutOpen - kDiodeDrop) * g1 - kSupply * g2) / (g1 + g2);
  d.aC45Open = alphaFor(kC45 / (g1 + g2), d.dt);
  d.aC45Closed = alphaFor(kR89 * kC45, d.dt);
  d.aC20Open = alphaFor(kR33 * kC20, d.dt);
  d.aC20Closed = alphaFor((kRateTh + kR125 * audioTaper(k.gateRate)) * kC20, d.dt);
  return d;
}

double thresholdDbu(double knob) {
  const double vThresh = -kR16 * thresholdWiper(knob) / kR18;
  const double vDet = (vThresh + 0.5) / (kR16 / kR17);
  return kDetRefDbu + vDet / kDetVoltsPerDb;
}

double ratioAt(double knob) {
  double z = 0.0, k = 0.0;
  ratioNetwork(knob, z, k);

  const double slope = kDetVoltsPerDb * (kR16 / kR17) * k * kGainU2a * (1.0 / kR80) /
                       (1.0 / kR79 + 1.0 / kR80 + 1.0 / (kR81 + 2500.0) + 1.0 / kR30) / kVcaVoltsPerDb;
  if (slope >= 0.999) return 1e9;
  return 1.0 / (1.0 - slope);
}

double gateThresholdVolts(double knob) {
  const double v7 = gateComparatorRef(knob, kOutClosed);
  return v7 >= 0.0 ? 0.0 : -v7 / (kR37 / kR39);
}

double attackSeconds(double knob) { return (kR19 + kR121 * audioTaper(knob)) * kC39; }
double releaseSeconds(double knob) { return (kR78 + kR122 * audioTaper(knob)) * kC40; }
double gateRateSeconds(double knob) { return (kRateTh + kR125 * audioTaper(knob)) * kC20; }

double gainDb(double knob) {
  const double g = std::clamp(knob, 0.0, 1.0);
  const double gainR = kR123 * g * (1.0 - g) + kR81;
  const double den = 1.0 / kR79 + 1.0 / kR80 + 1.0 / gainR + 1.0 / kR30;
  return (-kSupply + 2.0 * kSupply * g) / gainR / den / kVcaVoltsPerDb;
}

double Rms2252::volts() const {
  constexpr double ref = 0.7746 * 0.044668359215096;
  const double db = 10.0 * std::log10((ms_ + 1e-20) / (ref * ref));
  return std::clamp(db * kDetVoltsPerDb, -1.5, 1.5);
}

double GateInput::step(double volts, const Derived& d) {
  lp_ += (volts - lp_) * d.aHp;
  return std::fabs(rail((volts - lp_) * (kR37 / kR39)));
}

void Control::reset() {
  vOut_ = 0.0;
  c39_ = c40_ = v2_ = c37_ = v14_ = 0.0;
  ec_ = 0.0;
  c44_ = 0.0;
  outOpen_ = false;
  c45_ = -kDiodeDrop;
  gateOpen_ = false;
  c20_ = kRateTarget;
  c19_ = 0.0;
}

double Control::solveD8(double vOp, const Derived& d) {
  const double g83 = d.soft ? 1.0 / kR83 : 0.0;
  const double gz = 1.0 / d.zLoad;
  double lo = std::min(0.0, vOp), hi = std::max(0.0, vOp);
  double v = std::clamp(vOut_, lo, hi);
  for (int i = 0; i < 40; ++i) {
    const double e = fmath::exp(std::min((v - vOp) / kDiodeNVt, 60.0));
    const double f = v * gz + g83 * (v - vOp) + kDiodeIs * (e - 1.0);
    const double fd = gz + g83 + kDiodeIs / kDiodeNVt * e;
    if (f > 0.0) hi = v;
    else lo = v;
    double next = v - f / fd;
    if (next <= lo || next >= hi) next = 0.5 * (lo + hi);
    if (std::fabs(next - v) < 1e-10) {
      v = next;
      break;
    }
    v = next;
  }
  return v;
}

double Control::step(double vDet, double gateRect, const Derived& d) {
  const double vOp = rail(-(kR16 / kR17) * vDet + d.vThresh);
  vOut_ = solveD8(vOp, d);
  const double va = rail(kGainU2a * d.kRatio * vOut_);

  c39_ += (va - c39_) * d.aAttack;
  c40_ += (0.0 - c40_) * d.aRelease;
  if (d.peak) {
    if (c40_ > c39_) c40_ = c39_;
  } else {
    c40_ += (va - c40_) * d.aR82;
  }
  const double in5 = d.peak ? c40_ : va;

  v2_ += (kBiasV - v2_) * d.aPullUp;
  if (v2_ > in5) v2_ = in5;
  const double v11 = v2_ + (kBiasV - v2_) * (kR76 / kPullUpR);
  c37_ += (v2_ - c37_) * d.aC37;
  if (c37_ > v11) c37_ = v11;

  v14_ += (ec_ - v14_) * d.aC38;
  if (v14_ > c37_) v14_ = c37_;

  c44_ += (0.0 - c44_) * d.aC44;
  if (c44_ > -gateRect) c44_ = -gateRect;
  outOpen_ = c44_ < d.v7[outOpen_ ? 1 : 0];
  if (outOpen_) c45_ += (d.vC45Open - c45_) * d.aC45Open;
  else c45_ += (-kSupply - c45_) * d.aC45Closed;
  c45_ = std::max(c45_, -kDiodeDrop);
  gateOpen_ = c45_ > 0.0;
  if (gateOpen_) c20_ += (kQ1Sat - c20_) * d.aC20Open;
  else c20_ += (kRateTarget - c20_) * d.aC20Closed;
  const double u4 = rail(c20_);
  const double iD5 = std::max(0.0, c19_ - u4 - kDiodeDrop) / kR32;
  c19_ += d.dt / kC19 * (-iD5 - (c19_ - ec_) / kR30);

  ec_ = d.bypass ? 0.0 : (v14_ / kR80 + d.gainV / d.gainR + c19_ / kR30) / d.ecDen;

  compDb_ = d.bypass ? 0.0 : std::min(0.0, v14_ / kR80 / d.ecDen / kVcaVoltsPerDb);
  return ec_;
}

double Control::reductionDb() const { return compDb_; }

double Control::gateClosed() const { return std::clamp((kQ1Sat - c20_) / (kQ1Sat - kRateTarget), 0.0, 1.0); }

double AudioPath::vcaGainDb(double ec) { return std::clamp(ec / kVcaVoltsPerDb, -100.0, 40.0); }

double AudioPath::step(double vIn, double ec, const Derived& d) {
  lp_ += (vIn - lp_) * d.aCouple;
  const double v = vIn - lp_;

  const double gain = fmath::exp(vcaGainDb(ec) * 0.11512925464970229);
  return rail(v * (kR22 / kR23) * gain);
}

}
