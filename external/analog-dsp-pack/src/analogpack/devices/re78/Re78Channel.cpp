#include "analogpack/devices/re78/Re78Channel.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace analogpack::re78 {
namespace {
constexpr double kTwoPi = 2.0 * std::numbers::pi;

double rail(double v, double limit) {
  const double x = std::fabs(v) / limit;
  if (x < 0.6) return v;

  const double x2 = x * x, x4 = x2 * x2;
  return v / std::sqrt(std::sqrt(std::sqrt(1.0 + x4 * x4)));
}

double dbToGain(double db) { return std::pow(10.0, db / 20.0); }

const double kPreampGain = dbToGain(kPreampDb);
const double kLineGain = 1.0 + kR23 / kR22;
const double kTransformerGain = dbToGain(kTransformerDb);

constexpr double kCoreCornerHz = 4.0;
constexpr double kCoreRefVolts = 0.775 * 15.848931924611133 * 1.4142135623730951;
constexpr double kCoreRefFlux = kCoreRefVolts / (kTwoPi * 20.0);
constexpr double kCoreCubic = 4.0 * 0.003 * kCoreRefVolts / (kCoreRefFlux * kCoreRefFlux * kCoreRefFlux);

}

double voltsFullScale() { return kVoltsPerDb0 * std::sqrt(2.0) * dbToGain(kHeadroomDb); }

double potAttenuationDb(double pos) {
  if (pos <= 0.0) return INFINITY;
  return kPotScaleDb * (1.0 - std::clamp(pos, 0.0, 1.0));
}

double potPosition(double attenuationDb) { return 1.0 - std::clamp(attenuationDb / kPotScaleDb, 0.0, 1.0); }

fetcore::FetAttenuator::Settings fetSettings() {
  fetcore::FetAttenuator::Settings s;
  s.rSeries = kR3;
  s.rLoad = kR4;

  s.k = 0.02616;
  s.s = 0.035;
  s.restAttenuationDb = kRestAttenuationDb;
  s.gateShare = 0.5;
  s.linShare = 0.5;
  s.sourceShare = 0.0;
  return s;
}

void Channel::prepare(double oversampledRate) {
  dt_ = 1.0 / std::max(1.0, oversampledRate);
  fet_.setup(fetSettings());
  inGain_.prepare(oversampledRate, 15.0f);
  outGain_.prepare(oversampledRate, 15.0f);
  const double rcC6 = kC6 * kR3;
  hpC6A_ = rcC6 / (rcC6 + dt_);
  const double rcCore = 1.0 / (kTwoPi * kCoreCornerHz);
  coreA_ = rcCore / (rcCore + dt_);
  reset();
}

void Channel::reset() {
  fet_.reset();
  hpC6X_ = hpC6Y_ = 0.0;
  flux_ = coreX_ = coreY_ = 0.0;
  lastOut_ = 0.0;
  inGain_.reset(inGain_.target());
  outGain_.reset(outGain_.target());
}

void Channel::setPots(double inputPos, double outputPos) {
  const auto gain = [](double pos) { return pos <= 0.0 ? 0.0f : static_cast<float>(dbToGain(-potAttenuationDb(pos))); };
  inGain_.setTarget(gain(inputPos));
  outGain_.setTarget(gain(outputPos));
}

double Channel::toPreamp(double vIn, double vControl) {
  const double vDiff = rail(vIn, kRailVolts);
  const double vPot = vDiff * static_cast<double>(inGain_.next());
  hpC6Y_ = hpC6A_ * (hpC6Y_ + vPot - hpC6X_);
  hpC6X_ = vPot;
  const double vPad = fet_.process(hpC6Y_, vControl);
  return rail(vPad * kPreampGain, kRailVolts);
}

double Channel::toOutput(double vPre) {
  const double vPot = vPre * static_cast<double>(outGain_.next());
  const double vPrimary = rail(vPot * kLineGain, kRailVolts - kVbe);
  const double vSec = vPrimary * kTransformerGain;

  coreY_ = coreA_ * (coreY_ + vSec - coreX_);
  coreX_ = vSec;
  flux_ = flux_ * coreA_ + coreY_ * dt_;
  lastOut_ = coreY_ - kCoreCubic * flux_ * flux_ * flux_ * 0.25;
  return lastOut_;
}

double Channel::reductionDb(double vControl) const {
  return fet_.attenuationDb(vControl) - fet_.attenuationDb(0.0);
}

double Channel::controlForReduction(double db) const {
  return fet_.controlForAttenuation(db + fet_.attenuationDb(0.0));
}

}
