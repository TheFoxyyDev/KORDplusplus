#pragma once

#include "analogpack/devices/fetcore/FetAttenuator.h"

#include <array>

namespace analogpack::re76 {
enum Ratio { kRatio4, kRatio8, kRatio12, kRatio20, kRatioAll, kRatioNone, kRatioCount };

constexpr double kVoltsPerUnit = 0.7745967 * 1.4142136 * 7.9432823;

double potGain(double knob);
double potDb(double knob);

struct Controls {
  double input = 0.5, output = 0.5;
  double attack = 0.5;
  bool limiting = true;
  double release = 0.5;
  int ratio = kRatio4;
};

struct Parts {
  double r6 = 27e3;
  double r13 = 180.0, r14 = 180.0, r15 = 150.0, r16 = 30.0;
  double r21 = 7.5e3;
  double restDb = 1.0;
  double fetK = 0.0, fetS = 0.0;

  double r32 = 2e3, r33 = 1e3, r34 = 4.3e3;
  double transformerDb = 1.58;
  double inputClip = 13.5, preampClip = 13.0, lineClip = 14.5;

  double r22 = 56e3, r23 = 47e3, r24 = 56e3, r25 = 68e3, r26 = 56e3;
  double r60 = 1e6, r61 = 470e3;
  double r64 = 2.4e3, r65 = 270.0;
  double controlClip = 14.0;
  double r74 = 47e3, c19 = 6.8e-6;
  double r76 = 470.0, r77 = 25e3, c22 = 0.022e-6;
  double r78 = 5e6, r79 = 270e3, c27 = 0.22e-6;
  double r7 = 2.2e6, r9 = 2.2e6, c5 = 0.22e-6;
  double rOn = 190.0;

  double r42 = 470.0, r43 = 560.0, r44 = 1.5e3, r45 = 2.2e3, r87 = 150.0;

  std::array<double, kRatioCount> bias{};

  double chainShare(int ratio) const;

  static Parts standard();
};

class Channel {
public:
  void prepare(double rate, const Parts& parts = Parts::standard());
  void reset();
  void setControls(const Controls& c);

  double process(double volts);
  static void processLinked(Channel& a, Channel& b, double& va, double& vb);

  double line() const { return line_; }
  double gateControl() const { return 0.5 * (line_ + slow_); }
  double meterReductionDb() const;
  double actualReductionDb() const;
  const fetcore::FetAttenuator& attenuator() const { return fet_; }
  const Parts& parts() const { return parts_; }
  double tapGain(int ratio) const;
  double attackResistance(double knob) const;
  double releaseResistance(double knob) const;

private:
  struct Front {
    double pre = 0.0;
    double out = 0.0;
  };
  double front(double volts);
  double back(double pre);
  double drive() const;
  void updateTiming(double dt);
  void solveLine(Channel* other, double driveA, double driveB);

  Parts parts_{};
  fetcore::FetAttenuator fet_;
  double dt_ = 1.0 / 192000.0;
  double gp_ = 1.0, gl_ = 1.0, turns_ = 1.0, a0_ = 1.0, linShare_ = 0.5;
  std::array<double, kRatioCount> tap_{};

  Controls ctl_{};
  double inGain_ = 0.0, outGain_ = 0.0, inTarget_ = 0.0, outTarget_ = 0.0, smooth_ = 0.0;
  double timingStep_ = 0.0, attackG_ = 0.0, releaseG_ = 0.0, bias_ = 0.0;
  double decay_ = 0.0, charge_ = 0.0, divisor_ = 1.0, share_ = 0.0, recovery_ = 0.0, slowStep_ = 0.0;
  bool resting_ = true;

  double hpIn_ = 0.0, hpInPrev_ = 0.0, hpCoeff_ = 0.0;
  double pre_ = 0.0;
  double line_ = 0.0, slow_ = 0.0, c22v_ = 0.0;
  double q1_ = 0.0, q2_ = 0.0;
  double flux_ = 0.0, xfHp_ = 0.0, xfPrev_ = 0.0, xfCoeff_ = 0.0, fluxLeak_ = 0.0;
};

}
