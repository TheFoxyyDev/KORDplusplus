#include "analogpack/devices/re76/Re76Circuit.h"

#include <algorithm>
#include <cmath>

namespace analogpack::re76 {
namespace {
constexpr double kPi = 3.14159265358979323846;

double softClip(double x, double limit) {
  const double knee = 0.7 * limit;
  const double a = std::fabs(x);
  if (a <= knee) return x;
  const double rest = limit - knee;
  const double y = knee + rest * std::tanh((a - knee) / rest);
  return x < 0.0 ? -y : y;
}

double softClipAsym(double x, double up, double down) { return x >= 0.0 ? softClip(x, up) : softClip(x, down); }

double parallel(double a, double b) { return (a <= 0.0 || b <= 0.0) ? 0.0 : a * b / (a + b); }

constexpr double kMarks[9] = {-200.0, -48.0, -36.0, -30.0, -24.0, -18.0, -12.0, -6.0, 0.0};

}

double potDb(double knob) {
  const double x = std::clamp(knob, 0.0, 1.0) * 8.0;
  const int i = std::min(7, static_cast<int>(x));
  const double f = x - i;
  if (i == 0) {
    const double g = f * std::pow(10.0, kMarks[1] / 20.0);
    return g > 0.0 ? 20.0 * std::log10(g) : -200.0;
  }
  return kMarks[i] + f * (kMarks[i + 1] - kMarks[i]);
}

double potGain(double knob) {
  const double db = potDb(knob);
  return db <= -199.0 ? 0.0 : std::pow(10.0, db / 20.0);
}

double Parts::chainShare(int ratio) const {
  const double total = r87 + r42 + r43 + r44 + r45;
  switch (ratio) {
    case kRatio4: return r87 / total;
    case kRatio8: return (r87 + r42) / total;
    case kRatio12: return (r87 + r42 + r43) / total;
    case kRatio20: return (r87 + r42 + r43 + r44) / total;
    default: return r87 / (r87 + r45);
  }
}

Parts Parts::standard() {
  Parts p;

  p.fetK = 0.00094721;
  p.fetS = 0.065877;
  p.bias = {0.9120, 2.6611, 4.5192, 7.7799, 0.0};

  double sx = 0.0, sy = 0.0, sxx = 0.0, sxy = 0.0;
  for (int r = 0; r < 4; ++r) {
    const double x = p.chainShare(r), y = p.bias[static_cast<std::size_t>(r)];
    sx += x;
    sy += y;
    sxx += x * x;
    sxy += x * y;
  }
  const double slope = (4.0 * sxy - sx * sy) / (4.0 * sxx - sx * sx);
  const double offset = (sy - slope * sx) / 4.0;
  p.bias[kRatioAll] = std::max(0.0, offset + slope * p.chainShare(kRatioAll));
  return p;
}

void Channel::prepare(double rate, const Parts& parts) {
  parts_ = parts;
  dt_ = 1.0 / std::max(1000.0, rate);
  const Parts& p = parts_;

  const double b = p.r14 / (p.r13 + p.r14);
  const double gateAc = 0.5 * (1.0 + (p.r15 + p.r16) / (p.r13 + p.r14));
  linShare_ = (gateAc - b) / (1.0 - b);
  fetcore::FetAttenuator::Settings fs;
  fs.rSeries = p.r6;
  fs.rLoad = 0.0;
  fs.k = p.fetK;
  fs.s = p.fetS;
  fs.restAttenuationDb = p.restDb;
  fs.gateShare = 1.0;
  fs.linShare = linShare_;
  fs.sourceShare = b;
  fet_.setup(fs);

  gp_ = (p.r21 + p.r15 + p.r16 + p.r13 + p.r14) / (p.r13 + p.r14);
  gl_ = 1.0 + p.r34 / parallel(p.r32, p.r33);
  turns_ = std::pow(10.0, p.transformerDb / 20.0);
  a0_ = 1.0 + p.r64 / p.r65;

  const double load = parallel(p.r60, p.r61);
  auto tapOf = [&](double above, double below) {
    const double vth = below / (above + below);
    const double rth = parallel(above, below);
    return vth * load / (load + rth);
  };
  const double total = p.r26 + p.r25 + p.r24 + p.r22 + p.r23;
  tap_[kRatio4] = tapOf(total - p.r23, p.r23);
  tap_[kRatio8] = tapOf(p.r26 + p.r25 + p.r24, p.r22 + p.r23);
  tap_[kRatio12] = tapOf(p.r26 + p.r25, p.r24 + p.r22 + p.r23);
  tap_[kRatio20] = tapOf(p.r26, p.r25 + p.r24 + p.r22 + p.r23);
  tap_[kRatioAll] = tapOf(p.r26, p.r23);
  tap_[kRatioNone] = 0.0;

  hpCoeff_ = std::exp(-2.0 * kPi * 1.6 * dt_);
  xfCoeff_ = std::exp(-2.0 * kPi * 2.0 * dt_);
  fluxLeak_ = std::exp(-2.0 * kPi * 1.0 * dt_);
  smooth_ = 1.0 - std::exp(-dt_ / 0.02);
  timingStep_ = 0.0;
  setControls(ctl_);
  inGain_ = inTarget_;
  outGain_ = outTarget_;
  reset();
}

void Channel::reset() {
  resting_ = true;
  fet_.reset();
  hpIn_ = hpInPrev_ = 0.0;
  pre_ = 0.0;
  line_ = slow_ = c22v_ = 0.0;
  q1_ = q2_ = 0.0;
  flux_ = xfHp_ = xfPrev_ = 0.0;
}

double Channel::tapGain(int ratio) const { return tap_[static_cast<std::size_t>(std::clamp(ratio, 0, kRatioCount - 1))]; }

double Channel::attackResistance(double knob) const {
  const double w = std::clamp(knob, 0.0, 1.0);
  return parts_.r77 * (1.0 - w);
}

double Channel::releaseResistance(double knob) const {
  const double w = std::clamp(knob, 0.0, 1.0);

  return parts_.r78 * (1.0 - w) + parallel(parts_.r78 * w, parts_.r79);
}

void Channel::setControls(const Controls& c) {
  const bool fresh = timingStep_ == 0.0;
  if (fresh || c.input != ctl_.input) inTarget_ = potGain(c.input);
  if (fresh || c.output != ctl_.output) outTarget_ = potGain(c.output);
  if (fresh || c.ratio != ctl_.ratio)
    bias_ = parts_.bias[static_cast<std::size_t>(std::clamp(c.ratio, 0, kRatioCount - 1))];
  const bool timing = fresh || c.attack != ctl_.attack || c.release != ctl_.release;
  ctl_ = c;
  if (timing) updateTiming(dt_);
}

void Channel::updateTiming(double dt) {
  timingStep_ = dt;
  const double w = std::clamp(ctl_.attack, 0.0, 1.0);
  const double parallelR = parallel(parts_.r77 * w, parts_.r76);
  attackG_ = 1.0 / (attackResistance(w) + parts_.rOn);
  releaseG_ = 1.0 / std::max(1e3, releaseResistance(ctl_.release));
  decay_ = parallelR > 0.0 ? 1.0 + dt / (parallelR * parts_.c22) : 0.0;
  charge_ = dt * attackG_ / parts_.c22;
  divisor_ = decay_ + charge_;
  share_ = parallelR > 0.0 ? charge_ / divisor_ : 0.0;
  recovery_ = 1.0 / (1.0 + dt / (parts_.r74 * parts_.c19));
  slowStep_ = dt / (2.0 * parts_.r9 * parts_.c5);
}

double Channel::front(double volts) {
  inGain_ += (inTarget_ - inGain_) * smooth_;

  if (resting_ && volts == 0.0) return 0.0;
  resting_ = false;

  const double x = softClip(volts, parts_.inputClip);
  hpIn_ = hpCoeff_ * (hpIn_ + x - hpInPrev_);
  hpInPrev_ = x;

  const double node = fet_.process(hpIn_ * inGain_, gateControl());
  pre_ = softClipAsym(node * gp_, parts_.preampClip, 0.85 * parts_.preampClip);
  return pre_;
}

double Channel::back(double pre) {
  outGain_ += (outTarget_ - outGain_) * smooth_;
  const double line = softClip(pre * outGain_ * gl_, parts_.lineClip);

  xfHp_ = xfCoeff_ * (xfHp_ + line - xfPrev_);
  xfPrev_ = line;
  flux_ = fluxLeak_ * flux_ + xfHp_ * dt_;

  constexpr double kCore = 189.0;
  const double out = xfHp_ - kCore * flux_ * flux_ * flux_;
  return out * turns_;
}

double Channel::drive() const {
  const int r = std::clamp(ctl_.ratio, 0, kRatioCount - 1);
  if (!ctl_.limiting || r == kRatioNone) return 0.0;
  return softClip(a0_ * tap_[static_cast<std::size_t>(r)] * pre_, parts_.controlClip);
}

void Channel::solveLine(Channel* other, double driveA, double driveB) {
  if (resting_ && bias_ >= 0.0 && (!other || (other->resting_ && other->bias_ >= 0.0))) return;
  resting_ = false;
  if (other) other->resting_ = false;
  Channel* ch[2] = {this, other};
  const double dr[2] = {driveA, driveB};
  const int n = other ? 2 : 1;
  const double cap = parts_.c27 * n;
  double gRelease = 0.0;
  for (int j = 0; j < n; ++j) {
    if (ch[j]->timingStep_ != dt_) ch[j]->updateTiming(dt_);
    gRelease += ch[j]->releaseG_;
  }
  const double leak = 1.0 + dt_ * gRelease / cap;
  const double step = dt_ / cap;

  double e[2] = {0.0, 0.0}, g[2] = {0.0, 0.0}, al[2] = {0.0, 0.0}, be[2] = {0.0, 0.0};
  bool on[2] = {false, false};
  bool firstHalf[2] = {true, true};
  for (int j = 0; j < n; ++j) {
    Channel& c = *ch[j];
    const double bias = c.bias_;
    const double e1 = dr[j] - bias - c.q1_;
    const double e2 = -dr[j] - bias - c.q2_;
    firstHalf[j] = e1 >= e2;
    e[j] = std::max(e1, e2);
    g[j] = c.attackG_;
    on[j] = e[j] - c.c22v_ - line_ > 0.0;
  }
  double v = line_;
  for (int pass = 0; pass < 3; ++pass) {
    double num = line_, den = leak;
    for (int j = 0; j < n; ++j) {
      if (!on[j]) continue;
      Channel& c = *ch[j];
      if (c.decay_ > 0.0) al[j] = (c.c22v_ + c.charge_ * e[j]) / c.divisor_;
      be[j] = c.share_;
      num += step * g[j] * (e[j] - al[j]);
      den += step * g[j] * (1.0 - be[j]);
    }
    v = num / den;
    bool changed = false;
    for (int j = 0; j < n; ++j)
      if (on[j] && g[j] * (e[j] - al[j] - (1.0 - be[j]) * v) < 0.0) {
        on[j] = false;
        changed = true;
      }
    if (!changed) break;
  }
  for (int j = 0; j < n; ++j) {
    Channel& c = *ch[j];
    double current = 0.0;
    if (on[j]) {
      const double v22 = al[j] - be[j] * v;
      current = std::max(0.0, g[j] * (e[j] - v22 - v));
      c.c22v_ = c.decay_ > 0.0 ? v22 : 0.0;
    } else if (c.decay_ > 0.0) {
      c.c22v_ /= c.decay_;
    } else {
      c.c22v_ = 0.0;
    }

    const double qStep = current * dt_ / c.parts_.c19;
    (firstHalf[j] ? c.q1_ : c.q2_) += qStep;
    const double rec = c.recovery_;
    c.q1_ *= rec;
    c.q2_ *= rec;
  }
  for (int j = 0; j < n; ++j) {
    Channel& c = *ch[j];
    c.line_ = v;

    const double k = c.slowStep_;
    c.slow_ = (c.slow_ + k * v) / (1.0 + k);
  }
}

double Channel::process(double volts) {
  const double pre = front(volts);
  const double out = back(pre);
  solveLine(nullptr, drive(), 0.0);
  return out;
}

void Channel::processLinked(Channel& a, Channel& b, double& va, double& vb) {
  const double pa = a.front(va), pb = b.front(vb);
  va = a.back(pa);
  vb = b.back(pb);
  a.solveLine(&b, a.drive(), b.drive());
}

double Channel::meterReductionDb() const {
  return std::max(0.0, fet_.attenuationDb(line_) - fet_.attenuationDb(0.0));
}

double Channel::actualReductionDb() const {
  return std::max(0.0, fet_.attenuationDb(gateControl()) - fet_.attenuationDb(0.0));
}

}
