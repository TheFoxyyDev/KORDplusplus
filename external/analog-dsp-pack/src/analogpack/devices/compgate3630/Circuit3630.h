#pragma once

namespace analogpack::c3630 {
struct Knobs {
  double threshold = 0.5;
  double ratio = 0.5;
  double attack = 0.3;
  double release = 0.4;
  double gain = 0.5;
  double gateThreshold = 0;
  double gateRate = 0.3;
  bool peak = false;
  bool softKnee = false;
  bool bypass = false;
};

double audioTaper(double x);

struct Derived {
  double fs = 96000.0, dt = 1.0 / 96000.0;

  double rmsAlpha = 0.0;
  double vThresh = 0.0;
  double zLoad = 1000.0;
  double kRatio = 1.0;
  bool soft = false, peak = false, bypass = false;
  double aAttack = 0.0, aRelease = 0.0, aR82 = 0.0;
  double aPullUp = 0.0, aC37 = 0.0, aC38 = 0.0;
  double aCouple = 0.0;

  double gainV = 0.0, gainR = 3300.0;
  double ecDen = 1.0;

  double aHp = 0.0;
  double aC44 = 0.0;
  double v7[2] = {0.0, 0.0};
  double aC45Open = 0.0, vC45Open = 0.0, aC45Closed = 0.0;
  double aC20Open = 0.0, aC20Closed = 0.0;
};
Derived derive(const Knobs& k, double sampleRate);

double thresholdDbu(double knob);

double ratioAt(double knob);

double gateThresholdVolts(double knob);

double attackSeconds(double knob);
double releaseSeconds(double knob);

double gateRateSeconds(double knob);

double gainDb(double knob);

class Rms2252 {
public:
  void reset() { ms_ = 0.0; }
  void step(double squared, double alpha) { ms_ += (squared - ms_) * alpha; }
  double volts() const;
  double meanSquare() const { return ms_; }

private:
  double ms_ = 0.0;
};

class GateInput {
public:
  void reset() { lp_ = 0.0; }
  double step(double volts, const Derived& d);

private:
  double lp_ = 0.0;
};

class Control {
public:
  void reset();

  double step(double vDet, double gateRect, const Derived& d);

  double reductionDb() const;
  double gateClosed() const;
  bool gateOpen() const { return gateOpen_; }

private:
  double solveD8(double vOp, const Derived& d);

  double vOut_ = 0.0;
  double c39_ = 0.0, c40_ = 0.0, v2_ = 0.0, c37_ = 0.0, v14_ = 0.0;
  double ec_ = 0.0;

  double c44_ = 0.0;
  bool outOpen_ = false;
  double c45_ = -0.6;
  bool gateOpen_ = false;
  double c20_ = -11.25;
  double c19_ = 0.0;
  double compDb_ = 0.0;
};

class AudioPath {
public:
  void reset() { lp_ = 0.0; }

  double step(double vIn, double ec, const Derived& d);
  static double vcaGainDb(double ec);

private:
  double lp_ = 0.0;
};

double rail(double v);

}
