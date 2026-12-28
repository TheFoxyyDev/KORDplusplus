#include "analogpack/devices/fetcore/FetAttenuator.h"

#include "analogpack/core/FastMath.h"

#include <algorithm>
#include <cmath>

namespace analogpack::fetcore {
namespace {
double softplus(double x) {
  if (x > 35.0) return x;
  if (x < -35.0) return std::exp(x);
  return std::log1p(std::exp(x));
}

double logistic(double x) {
  if (x >= 0.0) return 1.0 / (1.0 + std::exp(-x));
  const double e = std::exp(x);
  return e / (1.0 + e);
}

void softplusLogistic(double x, double& sp, double& lg) { fmath::softplusLogistic(x, sp, lg); }

}

FetAttenuator::Current FetAttenuator::channel(double u, double vds) const {
  const double s2 = 2.0 * set_.s;
  double ls = 0.0, gs = 0.0, ld = 0.0, gd = 0.0;
  softplusLogistic(u * invS2_, ls, gs);
  softplusLogistic((u - vds) * invS2_, ld, gd);
  const double fs = s2 * ls, fd = s2 * ld;
  const double dfs = 2.0 * fs * gs;
  const double dfd = 2.0 * fd * gd;
  const double half = 0.5 * set_.k;
  return {half * (fs * fs - fd * fd), half * (dfs - dfd), half * dfd};
}

double FetAttenuator::conductance(double u) const {
  const double s2 = 2.0 * set_.s;
  const double l = softplus(u / s2);
  return 2.0 * set_.k * set_.s * l * logistic(u / s2);
}

double FetAttenuator::shuntGain(double g) const {
  const double gs = 1.0 / set_.rSeries;
  const double gl = set_.rLoad > 0.0 ? 1.0 / set_.rLoad : 0.0;

  return gs / (gs + gl + g * (1.0 - set_.sourceShare));
}

void FetAttenuator::setup(const Settings& s) {
  set_ = s;
  set_.rSeries = std::max(1.0, set_.rSeries);
  set_.s = std::max(1e-4, set_.s);
  set_.sourceShare = std::clamp(set_.sourceShare, 0.0, 0.95);

  const double gs = 1.0 / set_.rSeries;
  const double gl = set_.rLoad > 0.0 ? 1.0 / set_.rLoad : 0.0;
  const double want = (gs + gl) * (std::pow(10.0, std::max(0.0, set_.restAttenuationDb) / 20.0) - 1.0) /
                      (1.0 - set_.sourceShare);
  double lo = -3.0, hi = 3.0;
  for (int i = 0; i < 80; ++i) {
    const double mid = 0.5 * (lo + hi);
    (conductance(mid) < want ? lo : hi) = mid;
  }
  uRest_ = 0.5 * (lo + hi);
  invS2_ = 1.0 / (2.0 * set_.s);
  gSeries_ = gs;
  gLoad_ = gl;
  reset();
}

double FetAttenuator::gain(double control) const {
  return shuntGain(conductance(uRest_ + set_.gateShare * control));
}

double FetAttenuator::attenuationDb(double control) const {
  return 20.0 * std::log10(shuntGain(0.0) / gain(control));
}

double FetAttenuator::controlForAttenuation(double db) const {
  double lo = -5.0, hi = 20.0;
  for (int i = 0; i < 80; ++i) {
    const double mid = 0.5 * (lo + hi);
    (attenuationDb(mid) < db ? lo : hi) = mid;
  }
  return 0.5 * (lo + hi);
}

double FetAttenuator::process(double in, double control) {
  const double gs = gSeries_, gl = gLoad_;
  const double drain = 1.0 - set_.sourceShare;
  const double u0 = uRest_ + set_.gateShare * control;
  double v = node_;

  for (int it = 0; it < 3; ++it) {
    const double vds = drain * v;
    const Current c = channel(u0 + set_.linShare * vds, vds);
    const double f = (in - v) * gs - v * gl - c.id;
    const double df = -gs - gl - (c.dId_dU * set_.linShare + c.dId_dVds) * drain;
    double step = f / df;

    const double limit = std::fabs(in - v) + 1e-3;
    step = std::clamp(step, -limit, limit);
    v -= step;
    if (std::fabs(step) < 1e-9) break;
  }
  if (!std::isfinite(v)) v = in * shuntGain(conductance(u0));
  node_ = v;
  return v;
}

}
