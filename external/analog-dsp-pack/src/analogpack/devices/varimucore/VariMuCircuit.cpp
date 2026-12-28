#include "analogpack/devices/varimucore/VariMuCircuit.h"

#include <algorithm>
#include <cmath>

namespace analogpack::varimu {
namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr int kSections = 32;

double parallel(double a, double b) { return (a <= 0.0 || b <= 0.0) ? 0.0 : a * b / (a + b); }

double softTop(double x, double limit, double& slope) {
  const double knee = 0.7 * limit;
  if (x <= knee) {
    slope = 1.0;
    return x;
  }
  const double rest = limit - knee, z = (x - knee) / rest, d = 1.0 / (1.0 + z);
  slope = d * d;
  return knee + rest * z * d;
}

double muOf(const Parts& p, int j) {
  const double f = static_cast<double>(j) / static_cast<double>(kSections - 1);
  return p.muHigh * std::pow(p.muLow / p.muHigh, f);
}

double v1Current(const Parts& p, double k, double rpl, double rh, double v, double guess, double* slope) {
  std::array<double, kSections> wt{};
  double sum = 0.0;
  const double q = std::pow(p.muWeight, 1.0 / (kSections - 1));
  for (int j = 0; j < kSections; ++j) sum += (wt[static_cast<std::size_t>(j)] = std::pow(q, j));
  double lo = 0.0, hi = 0.05;
  double i = std::clamp(guess, lo, hi);
  double s = 0.0, dsdv = 0.0, dsdi = 0.0;
  for (int it = 0; it < 40; ++it) {
    s = dsdv = dsdi = 0.0;
    for (int j = 0; j < kSections; ++j) {
      const double mu = muOf(p, j);
      const double e = v - rh * i + (p.supplyV1 - rpl * i) / mu;
      if (e <= 0.0) continue;
      const double r = std::sqrt(e);
      const double w = wt[static_cast<std::size_t>(j)] / sum;
      s += w * e * r;
      dsdv += 1.5 * w * r;
      dsdi -= 1.5 * w * r * (rh + rpl / mu);
    }
    const double f = i - k * s;
    if (f > 0.0) hi = i; else lo = i;
    const double df = 1.0 - k * dsdi;
    double next = i - f / df;
    if (!(next > lo && next < hi)) next = 0.5 * (lo + hi);
    if (std::fabs(next - i) < 1e-12) {
      i = next;
      break;
    }
    i = next;
  }
  if (slope) *slope = k * dsdv / (1.0 - k * dsdi);
  return i;
}

}

double Parts::biasResistor(int ratio) const {
  switch (ratio) {
    case kRatio2: return r47;
    case kRatio4: return r46;
    case kRatio8: return r45;
    default: return r39;
  }
}

double Parts::biasVolts(int ratio) const {
  const double r = biasResistor(ratio);
  return supplyV1 * r / (r38 + r);
}

double Parts::attackResistance(double wiper) const {
  const double w = std::clamp(wiper, 0.0, 1.0);
  return parallel(r33 * w, r32) + r33 * (1.0 - w);
}

double Parts::releaseResistance(double wiper) const {
  const double w = std::clamp(wiper, 0.0, 1.0);
  return r34 * (1.0 - w) + parallel(r34 * w, r35);
}

double Parts::commonCathode() const { return parallel(r9, r10 + r11); }

double Parts::t1Ratio() const { return std::sqrt((r2 + r3 + r4 + r5) / rSource); }

Parts Parts::standard(Model model) {
  Parts p;
  p.model = model;
  if (model == kModelLimiter) p.cathodeV1 = 1.85;

  p.muHigh = 100.0;
  p.muLow = 7.0;
  p.muWeight = 0.01;
  p.n2 = 0.29;
  p.n3 = 6.7;
  return p;
}

void RemoteCutoffTable::build(const Parts& p, double plateResistance, double ownCathode, double k) {
  double guess = 0.0;
  for (int n = 0; n < kSize; ++n) {
    const double v = kLo + (kHi - kLo) * n / (kSize - 1);
    double slope = 0.0;
    guess = v1Current(p, k, plateResistance, ownCathode, v, guess, &slope);
    i_[static_cast<std::size_t>(n)] = static_cast<float>(guess);
    g_[static_cast<std::size_t>(n)] = static_cast<float>(slope);
  }
}

double RemoteCutoffTable::current(double vgk, double& slope) const {
  const double x = (std::clamp(vgk, kLo, kHi) - kLo) / (kHi - kLo) * (kSize - 1);
  const int n = std::min(kSize - 2, static_cast<int>(x));
  const double f = x - n;
  const auto a = static_cast<std::size_t>(n), b = a + 1;
  slope = g_[a] + f * (g_[b] - g_[a]);
  const double i = i_[a] + f * (i_[b] - i_[a]);
  if (vgk > kHi) return i + slope * (vgk - kHi);
  return i;
}

double Channel::Core::run(double x) {
  const double h = hp.run(x);
  flux = flux * leak + h * scale;
  return h - sat * flux * flux * flux;
}

void Channel::prepare(double rate, const Parts& parts) {
  parts_ = parts;
  dt_ = 1.0 / std::max(1000.0, rate);
  const Parts& p = parts_;
  n1_ = p.t1Ratio();
  loTap_ = p.r3 / (p.r2 + p.r3);
  rkc_ = p.commonCathode();

  {
    const double rpl = p.r12 + 0.5 * p.r13, rh = parallel(p.r7, 0.5 * p.r6);
    double lo = 1e-6, hi = 1.0;
    for (int it = 0; it < 60; ++it) {
      const double k = std::sqrt(lo * hi);
      const double i = v1Current(p, k, rpl, rh, -p.cathodeV1, 0.0, nullptr);
      (2.0 * i * rkc_ > p.cathodeV1 ? hi : lo) = k;
    }
    k1_ = std::sqrt(lo * hi);
  }
  buildTable();

  const double gm2 = 1.5 * p.iq2 / p.veff2;
  rl2_ = parallel(parallel(p.r23, p.r27), p.mu2 / gm2);
  rth_ = parallel(p.r18, p.r22);
  rpar_ = parallel(p.r19, rth_);
  buildV2Table();

  veff3_ = p.plateV3 / p.mu3 - p.cathodeV3;
  feedbackShare_ = rpar_ / rth_;
  plateShare_ = 1.0 / p.mu3;
  slope3_ = 1.5 * p.iq3 / veff3_;
  c6dt_ = p.c6 / dt_;
  c5dt_ = p.c5 / dt_;
  diodeOhms_ = 1.0 / (c6dt_ + 1.0 / p.r36);
  z3_ = p.n3 * p.n3 * (p.r30 + p.rLoad);
  secGain_ = p.rLoad / (p.rLoad + p.r30) / p.n3;

  auto core = [this](Core& c, double fc, double vref, double fref, double hd3) {
    c.hp.a = 1.0 / (1.0 + 2.0 * kPi * fc * dt_);
    c.leak = std::exp(-2.0 * kPi * 1.0 * dt_);
    c.scale = 2.0 * kPi * fref * dt_ / vref;
    c.sat = 4.0 * hd3 * vref;
  };
  core(t1_, 3.0, 12.0, 30.0, 0.01);
  core(t2_, 4.0, 60.0, 30.0, 0.004);
  core(t3_, 3.0, 20.0, 30.0, 0.01);
  lpA_ = 1.0 - std::exp(-2.0 * kPi * 60000.0 * dt_);
  smooth_ = 1.0 - std::exp(-dt_ / 0.02);

  balPlate_ = balCathode_ = -1.0;
  setControls(ctl_);
  inGain_ = inTarget_;
  outGain_ = outTarget_;
  reset();
}

void Channel::buildTable() {
  const Parts& p = parts_;
  const double rl0 = p.r12 + 0.5 * p.r13, rh0 = parallel(p.r7, 0.5 * p.r6);
  tab_.build(p, rl0, rh0, k1_);
  double g = 0.0;
  tab_.current(-p.cathodeV1, g);
  g0_ = g;
}

void Channel::applyBalance() {
  const Parts& p = parts_;
  const double pb = std::clamp(ctl_.plateBalance, 0.0, 1.0), cb = std::clamp(ctl_.cathodeBalance, 0.0, 1.0);
  rlA_ = p.r12 + pb * p.r13;
  rlB_ = p.r14 + (1.0 - pb) * p.r13;
  const double rh0 = parallel(p.r7, 0.5 * p.r6);
  const double rhA = parallel(p.r7, cb * p.r6), rhB = parallel(p.r8, (1.0 - cb) * p.r6);
  sc_[0] = (1.0 + g0_ * rh0) / (1.0 + g0_ * rhA);
  sc_[1] = (1.0 + g0_ * rh0) / (1.0 + g0_ * rhB);
  const double refl = 0.5 * (p.r15 + p.r17) / (p.n2 * p.n2);
  rlAcA_ = parallel(rlA_, refl);
  rlAcB_ = parallel(rlB_, refl);
  balPlate_ = ctl_.plateBalance;
  balCathode_ = ctl_.cathodeBalance;

  double vk = p.cathodeV1;
  for (int it = 0; it < 30; ++it) {
    double ga = 0.0, gb = 0.0;
    const double ia = cur(0, -vk, ga), ib = cur(1, -vk, gb);
    vk -= (vk - rkc_ * (ia + ib)) / (1.0 + rkc_ * (ga + gb));
  }
  vkq_ = vk;
}

void Channel::reset() {
  vk1_ = vkq_;
  v3_ = v3Prev_ = 0.0;
  lp_ = 0.0;
  for (Core* c : {&t1_, &t2_, &t3_}) {
    c->hp.x1 = c->hp.y1 = 0.0;
    c->flux = 0.0;
  }

  double ga = 0.0, gb = 0.0;
  t2_.hp.x1 = -(rlAcA_ * cur(0, -vkq_, ga) - rlAcB_ * cur(1, -vkq_, gb));
  vc5_ = vp_ = 0.0;
  vb_ = vbTarget_;
  u6_ = u7_ = vb_;
  vkd_[0] = vkd_[1] = vb_;
}

void Channel::setControls(const Controls& c) {
  const Parts& p = parts_;
  const bool fresh = balPlate_ < 0.0;
  if (fresh || c.inputAttDb != ctl_.inputAttDb || c.vernier != ctl_.vernier) {
    const double att = std::pow(10.0, -std::clamp(c.inputAttDb, 0.0, 60.0) / 20.0);
    const double r1 = p.r1 * std::clamp(c.vernier, 0.0, 1.0);

    inTarget_ = att * (2.0 * p.rSource) / (2.0 * p.rSource + r1);
  }
  if (fresh || c.outputAttDb != ctl_.outputAttDb)
    outTarget_ = std::pow(10.0, -std::clamp(c.outputAttDb, 0.0, 60.0) / 20.0);
  const bool timing = fresh || c.attack != ctl_.attack || c.release != ctl_.release || c.ratio != ctl_.ratio;
  ctl_ = c;
  if (timing) updateTiming();
  if (std::fabs(c.plateBalance - balPlate_) > 1e-6 || std::fabs(c.cathodeBalance - balCathode_) > 1e-6) {
    if (k1_ > 0.0) applyBalance();
  }
}

void Channel::updateTiming() {
  const Parts& p = parts_;
  rAtt_ = p.attackResistance(ctl_.attack);
  rRel_ = p.releaseResistance(ctl_.release);
  attackG_ = 1.0 / rAtt_;
  releaseG_ = 1.0 / rRel_;
  const int r = std::clamp(ctl_.ratio, 0, kRatioCount - 1);
  const double rb = p.biasResistor(r);
  vbTarget_ = p.supplyV1 * rb / (p.r38 + rb);
  rbTh_ = parallel(p.r38, rb);
  tap_ = p.tap[static_cast<std::size_t>(r)];
}

double Channel::cathodeSolve(double ga, double gb) {
  double vk = vk1_;
  for (int it = 0; it < 4; ++it) {
    double sa = 0.0, sb = 0.0;
    const double ia = cur(0, ga - vk, sa), ib = cur(1, gb - vk, sb);
    const double step = (vk - rkc_ * (ia + ib)) / (1.0 + rkc_ * (sa + sb));
    vk -= step;
    if (std::fabs(step) < 1e-7) break;
  }
  return vk;
}

double Channel::stageV1(double drive, double& diffOut) {
  const double ga = vc5_ + drive, gb = vc5_ - drive;
  vk1_ = cathodeSolve(ga, gb);
  double sa = 0.0, sb = 0.0;
  const double ia = cur(0, ga - vk1_, sa), ib = cur(1, gb - vk1_, sb);
  diffOut = -(rlAcA_ * ia - rlAcB_ * ib);
  return vk1_;
}

void Channel::buildV2Table() {
  const Parts& p = parts_;
  double x = 0.0;
  for (int n = 0; n < kV2Size; ++n) {
    const double c = kV2Lo + (kV2Hi - kV2Lo) * n / (kV2Size - 1);
    double lo = -1e3, hi = 1e3, di = 0.0, gm = 0.0;
    for (int it = 0; it < 100; ++it) {
      const double e = 1.0 + x / p.veff2;
      if (e <= 0.0) {
        di = -p.iq2;
        gm = 0.0;
      } else {
        const double r = std::sqrt(e);
        di = p.iq2 * (e * r - 1.0);
        gm = 1.5 * p.iq2 / p.veff2 * r;
      }
      const double f = x + rpar_ * di - c;
      (f > 0.0 ? hi : lo) = x;
      double next = x - f / (1.0 + rpar_ * gm);
      if (!(next > lo && next < hi)) next = 0.5 * (lo + hi);
      if (std::fabs(next - x) < 1e-10) break;
      x = next;
    }
    v2di_[static_cast<std::size_t>(n)] = static_cast<float>(di);
    v2gm_[static_cast<std::size_t>(n)] = static_cast<float>(gm);
  }
}

Channel::Pair Channel::pairV2(double grid, double feedback, Pair& dPlateDfb) const {
  const double c = grid - rpar_ * feedback / rth_;
  const double bounded = std::clamp(c, kV2Lo, kV2Hi);
  const Pair pos = (Pair{bounded, -bounded} - kV2Lo) / (kV2Hi - kV2Lo) * double(kV2Size - 1);
  const auto a = static_cast<std::size_t>(std::min(kV2Size - 2, static_cast<int>(pos[0])));
  const auto b = static_cast<std::size_t>(std::min(kV2Size - 2, static_cast<int>(pos[1])));
  const Pair f = pos - Pair{double(a), double(b)};
  const auto read = [&](const auto& t) {
    return Pair{t[a], t[b]} + f * Pair{t[a + 1] - t[a], t[b + 1] - t[b]};
  };
  const Pair gm = read(v2gm_);
  Pair di = read(v2di_);
  const Pair den = 1.0 + rpar_ * gm;
  if (c > kV2Hi) di[0] += gm[0] / den[0] * (c - kV2Hi);
  if (-c > kV2Hi) di[1] += gm[1] / den[1] * (-c - kV2Hi);
  dPlateDfb = rl2_ * gm * feedbackShare_ / den;
  return -rl2_ * di;
}

double Channel::v3Current(double grid, double plate, double& dI) const {
  const Parts& p = parts_;
  const double e = 1.0 + (grid + plate / p.mu3) / veff3_;
  if (e <= 0.0) {
    dI = 0.0;
    return 0.0;
  }
  const double r = std::sqrt(e);
  dI = slope3_ * r;
  return p.iq3 * e * r;
}

double Channel::solveOutput(double gridDiff) {
  const Parts& p = parts_;
  const double ua = 0.5 * gridDiff;
  const double limit = p.cathodeV3;
  double lo = -2.0 * p.plateV3, hi = 2.0 * p.plateV3;
  double v = std::clamp(2.0 * v3_ - v3Prev_, lo, hi);
  if (v == 0.0 && ua == 0.0) return 0.0;
  for (int it = 0; it < 40; ++it) {
    double dia = 0.0, dib = 0.0, sa = 0.0, sb = 0.0;
    Pair dg;
    const Pair plate = pairV2(ua, 0.5 * v, dg);
    const double gA = softTop(plate[0], limit, sa), gB = softTop(plate[1], limit, sb);
    const double ia = v3Current(gA, v, dia), ib = v3Current(gB, -v, dib);
    const double f = v + z3_ * (ia - ib);

    if (f == 0.0) break;
    (f > 0.0 ? hi : lo) = v;
    const double df = 1.0 + z3_ * (dia * (sa * dg[0] * 0.5 + plateShare_) + dib * (sb * dg[1] * 0.5 + plateShare_));
    double next = v - f / df;
    if (!(next > lo && next < hi)) next = 0.5 * (lo + hi);
    const bool done = std::fabs(next - v) < 2e-3;
    v = next;
    if (done) break;
  }
  return v;
}

double Channel::process(double volts) {
  inGain_ += (inTarget_ - inGain_) * smooth_;
  outGain_ += (outTarget_ - outGain_) * smooth_;

  const double sec = n1_ * t1_.run(volts * inGain_);
  const double drive = 0.5 * sec * (ctl_.gainHigh ? 1.0 : loTap_);

  double v1 = 0.0;
  stageV1(drive, v1);
  const double grid2 = parts_.n2 * t2_.run(v1);

  const double v3 = solveOutput(grid2);
  v3Prev_ = v3_;
  v3_ = v3;

  const double out = -t3_.run(v3_ * secGain_);
  lp_ += (out - lp_) * lpA_;
  return lp_ * outGain_;
}

namespace {
struct DiodeNet {
  double a[2] = {0.0, 0.0};
  double b = 0.0;
  double g = 0.0;
  double id(int i, double vp, double& slope) const {
    const double s = vp - a[i];
    if (s <= 0.0) {
      slope = 0.0;
      return 0.0;
    }
    double c = g * s * std::sqrt(s) / (1.0 + 1.5 * g * b * std::sqrt(s));
    for (int it = 0; it < 1; ++it) {
      const double e = std::max(0.0, s - b * c);
      const double r = std::sqrt(e);
      const double f = c - g * e * r;
      c -= f / (1.0 + 1.5 * g * b * r);
    }
    const double r = std::sqrt(std::max(0.0, s - b * c));
    slope = 1.5 * g * r / (1.0 + 1.5 * g * b * r);
    return std::max(0.0, c);
  }
};

double solveNode(const DiodeNet& n, double e, double f, double ga, double gr, double guess,
                 double id[2]) {
  const double free = (e * ga) / (gr + (1.0 - f) * ga);
  const double lowA = std::min(n.a[0], n.a[1]);
  if (free <= lowA) {
    id[0] = id[1] = 0.0;
    return free;
  }
  double lo = lowA, hi = free;
  double vp = std::clamp(guess, lo, hi);
  for (int it = 0; it < 12; ++it) {
    double s0 = 0.0, s1 = 0.0;
    const double i0 = n.id(0, vp, s0), i1 = n.id(1, vp, s1);
    const double h = -vp * gr + (e + (f - 1.0) * vp) * ga - i0 - i1;
    if (h > 0.0) lo = vp; else hi = vp;
    const double dh = -gr + (f - 1.0) * ga - s0 - s1;
    double next = vp - h / dh;
    if (!(next > lo && next < hi)) next = 0.5 * (lo + hi);
    if (std::fabs(next - vp) < 1e-7) {
      vp = next;
      break;
    }
    vp = next;
  }
  double s = 0.0;
  id[0] = n.id(0, vp, s);
  id[1] = n.id(1, vp, s);
  return vp;
}

}

void Channel::control() { controlLinked(*this, *this); }

void Channel::controlLinked(Channel& a, Channel& b) {
  const bool linked = &a != &b;
  Channel* chans[2] = {&a, &b};
  const int count = linked ? 2 : 1;
  DiodeNet nets[2];
  bool idle = true;
  double vpNew[2] = {a.vp_, b.vp_}, ids[2][2] = {};
  for (int c = 0; c < count; ++c) {
    Channel& ch = *chans[c];
    const Parts& p = ch.parts_;
    const double cdt = ch.c6dt_;
    DiodeNet& n = nets[c];
    n.b = ch.diodeOhms_;
    n.g = p.diodePerveance;
    const double ta = ch.tap_ * ch.v3_, tb = -ch.tap_ * ch.v3_;
    n.a[0] = n.b * (cdt * (ta + ch.u6_) + ch.vb_ / p.r36);
    n.a[1] = n.b * (cdt * (tb + ch.u7_) + ch.vb_ / p.r36);

    idle &= ch.vc5_ == 0.0 && ch.vp_ == 0.0 && n.a[0] >= 0.0 && n.a[1] >= 0.0;
  }
  const bool attached = a.ctl_.limiting;
  double vc5 = 0.0;
  if (attached && !idle) {
    const double storage = a.c5dt_ * count;
    double den = storage + a.attackG_;
    if (linked) den += b.attackG_;
    const double feedback[2] = {a.attackG_ / den, b.attackG_ / den};
    for (int it = 0; it < (linked ? 3 : 1); ++it) {
      for (int c = 0; c < count; ++c) {
        Channel& ch = *chans[c];
        double num = storage * ch.vc5_;
        if (linked) num += vpNew[1 - c] / chans[1 - c]->rAtt_;
        vpNew[c] = solveNode(nets[c], num / den, feedback[c], ch.attackG_, ch.releaseG_, vpNew[c], ids[c]);
      }
    }
    double num = storage * a.vc5_;
    for (int c = 0; c < count; ++c) num += vpNew[c] / chans[c]->rAtt_;
    vc5 = num / den;
  } else {
    vpNew[0] = vpNew[1] = 0.0;
  }
  for (int c = 0; c < count; ++c) {
    Channel& ch = *chans[c];
    const Parts& p = ch.parts_;
    const DiodeNet& n = nets[c];

    ch.vc5_ = attached ? vc5 : 0.0;
    ch.vp_ = vpNew[c];
    const double ta = ch.tap_ * ch.v3_, tb = -ch.tap_ * ch.v3_;
    ch.vkd_[0] = n.a[0] + n.b * ids[c][0];
    ch.vkd_[1] = n.a[1] + n.b * ids[c][1];
    ch.u6_ = ch.vkd_[0] - ta;
    ch.u7_ = ch.vkd_[1] - tb;

    const double i = (ch.vbTarget_ - ch.vb_) / ch.rbTh_ + (ch.vkd_[0] - ch.vb_) / p.r36 + (ch.vkd_[1] - ch.vb_) / p.r36;
    ch.vb_ += ch.dt_ * i / p.c8a;
  }
}

double Channel::meterReductionDb() const {
  return vkq_ > 0.0 && vk1_ > 0.0 ? std::max(0.0, -20.0 * std::log10(vk1_ / vkq_)) : 0.0;
}

double Channel::meterDbAt(double controlVolts) const {
  double vk = vkq_;
  for (int it = 0; it < 40; ++it) {
    double sa = 0.0, sb = 0.0;
    const double ia = cur(0, controlVolts - vk, sa), ib = cur(1, controlVolts - vk, sb);
    vk -= (vk - rkc_ * (ia + ib)) / (1.0 + rkc_ * (sa + sb));
  }
  return vk > 0.0 ? -20.0 * std::log10(vk / vkq_) : 200.0;
}

double Channel::smallSignalGainDb(double controlVolts) const {
  double vk = vkq_;
  for (int it = 0; it < 40; ++it) {
    double sa = 0.0, sb = 0.0;
    const double ia = cur(0, controlVolts - vk, sa), ib = cur(1, controlVolts - vk, sb);
    vk -= (vk - rkc_ * (ia + ib)) / (1.0 + rkc_ * (sa + sb));
  }
  double sa = 0.0, sb = 0.0, qa = 0.0, qb = 0.0;
  cur(0, controlVolts - vk, sa);
  cur(1, controlVolts - vk, sb);
  cur(0, -vkq_, qa);
  cur(1, -vkq_, qb);
  const double now = rlAcA_ * sa + rlAcB_ * sb, rest = rlAcA_ * qa + rlAcB_ * qb;
  return now > 0.0 && rest > 0.0 ? 20.0 * std::log10(now / rest) : -200.0;
}

}
