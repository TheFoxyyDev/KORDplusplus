#include "analogpack/devices/lacomp/LevelingAmp.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace analogpack::lacomp {
namespace {
constexpr double kDbmVolts = 0.775;
constexpr double kFullScaleDbm = 22.0;
constexpr double kCouplingHz = 8.0;
constexpr double kFluxRefHz = 20.0, kFluxRefVolts = 10.0;

}

double voltsPerUnit() { return kDbmVolts * std::pow(10.0, kFullScaleDbm / 20.0) * std::numbers::sqrt2; }

double dbmOfPeak(double peak) {
  const double rms = std::max(peak, 1e-12) * voltsPerUnit() / std::numbers::sqrt2;
  return 20.0 * std::log10(rms / kDbmVolts);
}

double audioTaper(double position) {
  const double p = std::clamp(position, 0.0, 1.0);
  return (std::pow(10.0, 2.0 * p) - 1.0) / 99.0;
}

Divider divide(double x, bool limit) {
  const double g = std::max(x, 0.0) / kR6;
  const double source = 1.0 / kR6;
  Divider d;
  if (!limit) {
    d.a = d.b = source / (1.0 / kR6 + 1.0 / kR1 + 1.0 / kR2 + g);
    return d;
  }
  const double a11 = 1.0 / kR6 + 1.0 / kR2 + 1.0 / kR7, a12 = -1.0 / kR7, a22 = 1.0 / kR7 + 1.0 / kR1 + g;
  const double det = a11 * a22 - a12 * a12;
  d.a = source * a22 / det;
  d.b = source * (-a12) / det;
  return d;
}

double reductionDb(double x, bool limit) { return 20.0 * std::log10(divide(0.0, limit).b / divide(x, limit).b); }

void SidechainFilter::prepare(double sampleRate) {
  fs_ = sampleRate > 0.0 ? sampleRate : 48000.0;
  hpC_ = 1.0 / (1.0 + 2.0 * std::numbers::pi * kCouplingHz / fs_);
  r37_ = -1.0;
  setR37(0.0);
  reset();
}

void SidechainFilter::setR37(double ohms) {
  ohms = std::clamp(ohms, 0.0, kR37Max);
  if (ohms == r37_) return;
  r37_ = ohms;
  if (ohms < 1.0) {
    b0_ = 1.0;
    b1_ = a1_ = 0.0;
    return;
  }

  const double tau = ohms * kC12;
  const double n0 = kR2, n1 = kR2 * tau, d0 = kR2 + ohms, d1 = tau * kR2;
  const double wp = d0 / d1;
  double k = 2.0 * fs_;
  if (wp < 0.8 * std::numbers::pi * fs_) k = wp / std::tan(wp / (2.0 * fs_));
  const double norm = d0 + d1 * k;
  b0_ = (n0 + n1 * k) / norm;
  b1_ = (n0 - n1 * k) / norm;
  a1_ = (d0 - d1 * k) / norm;
}

double SidechainFilter::process(double x) {
  hp_ = hpC_ * (hp_ + x - hpIn_);
  hpIn_ = x;
  const double y = b0_ * hp_ + z_;
  z_ = b1_ * hp_ - a1_ * y;
  return y;
}

double SidechainFilter::magnitude(double r37, double hz) {
  r37 = std::clamp(r37, 0.0, kR37Max);
  const double w = 2.0 * std::numbers::pi * hz, tau = r37 * kC12;
  const double nr = kR2, ni = kR2 * tau * w, dr = kR2 + r37, di = tau * kR2 * w;
  return std::sqrt((nr * nr + ni * ni) / (dr * dr + di * di));
}

void OutputStage::prepare(double sampleRate) {
  const double fs = sampleRate > 0.0 ? sampleRate : 192000.0;
  fluxStep_ = 2.0 * std::numbers::pi * kFluxRefHz / fs;
  fluxLeak_ = 1.0 - 2.0 * std::numbers::pi * 0.5 / fs;
  reset();
}

double OutputStage::curve(double volts) {
  static const double bias = std::atanh(kEven);
  static const double t = std::tanh(bias), slope = 1.0 - t * t;
  const double u = volts / kClipVolts;
  return kClipVolts * (std::tanh(u + bias) - t) / slope;
}

double OutputStage::process(double volts) {
  const double v = curve(volts);

  const double f = flux_;
  const double magnetizing =
      kFluxRefVolts * ((kCoreHz / kFluxRefHz) * f + kCoreSaturation * f * f * f / (1.0 + 0.25 * f * f));
  const double out = v - magnetizing;
  flux_ = flux_ * fluxLeak_ + fluxStep_ * out / kFluxRefVolts;
  return out;
}

void Leveler::prepare(double sampleRate) {
  for (OptoCell& c : cell_) c.prepare(sampleRate);
  for (SidechainFilter& s : sc_) s.prepare(sampleRate);
  reset();
}

void Leveler::reset() {
  for (OptoCell& c : cell_) c.reset();
  for (SidechainFilter& s : sc_) s.reset();
}

void Leveler::setControls(double peakReduction, bool limit, double r37, bool linked) {
  peak_ = audioTaper(peakReduction) * kSidechainGain;
  if (linked && !linked_) cell_[1] = cell_[0];
  if (!linked && linked_) cell_[1] = cell_[0];
  limit_ = limit;
  linked_ = linked;
  norm0_ = divide(0.0, limit).b;
  for (SidechainFilter& s : sc_) s.setR37(r37);
}

void Leveler::process(double* volts, int channels) {
  channels = std::clamp(channels, 1, 2);
  std::array<double, 2> drive{};
  for (int c = 0; c < channels; ++c) {
    const auto i = static_cast<std::size_t>(c);
    const Divider d = divide(cell_[linked_ ? 0 : i].conductance(), limit_);
    const double vs = volts[c];
    volts[c] = vs * d.b / norm0_;
    drive[i] = sc_[i].process(vs * d.a) * peak_;
  }
  auto light = [](double v) { return OptoCell::light(kDriverLimit * std::tanh(v / kDriverLimit)); };
  if (linked_ || channels == 1) {
    const double v = channels == 2 ? 0.5 * (drive[0] + drive[1]) : drive[0];
    cell_[0].step(light(v));
    if (!linked_) cell_[1] = cell_[0];
  } else {
    for (int c = 0; c < 2; ++c) cell_[static_cast<std::size_t>(c)].step(light(drive[static_cast<std::size_t>(c)]));
  }
}

double Leveler::reductionDb(int channel) const { return lacomp::reductionDb(conductance(channel), limit_); }

}
