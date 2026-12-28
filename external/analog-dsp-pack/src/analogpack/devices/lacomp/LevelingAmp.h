#pragma once

#include "analogpack/devices/lacomp/OptoCell.h"

#include <array>

namespace analogpack::lacomp {
inline constexpr double kR6 = 68.0e3, kR7 = 2.7e3, kR1 = 100.0e3, kR2 = 100.0e3;
inline constexpr double kR37Max = 1.0e6, kC12 = 1.0e-9;

double voltsPerUnit();

double dbmOfPeak(double peak);

double audioTaper(double position);

struct Divider {
  double a = 0.0, b = 0.0;
};
Divider divide(double x, bool limit);

double reductionDb(double x, bool limit);

class SidechainFilter {
public:
  void prepare(double sampleRate);
  void setR37(double ohms);
  void reset() { z_ = hp_ = hpIn_ = 0.0; }
  double process(double x);

  static double magnitude(double r37, double hz);

private:
  double fs_ = 48000.0, r37_ = -1.0;
  double b0_ = 1.0, b1_ = 0.0, a1_ = 0.0, z_ = 0.0;
  double hpC_ = 1.0, hp_ = 0.0, hpIn_ = 0.0;
};

class OutputStage {
public:
  static constexpr double kClipVolts = 40.0;
  static constexpr double kEven = 0.075;
  static constexpr double kCoreHz = 4.6;
  static constexpr double kCoreSaturation = 0.006;

  void prepare(double sampleRate);
  void reset() { flux_ = 0.0; }
  double process(double volts);
  static double curve(double volts);

private:
  double fluxStep_ = 0.0, fluxLeak_ = 1.0, flux_ = 0.0;
};

class Leveler {
public:

  static constexpr double kSidechainGain = 50.0;
  static constexpr double kDriverLimit = 30.0;

  void prepare(double sampleRate);
  void reset();

  void setControls(double peakReduction, bool limit, double r37, bool linked);

  void process(double* volts, int channels);

  double conductance(int channel) const { return cell_[static_cast<std::size_t>(linked_ ? 0 : channel)].conductance(); }
  double reductionDb(int channel) const;
  const OptoCell& cell(int channel) const { return cell_[static_cast<std::size_t>(linked_ ? 0 : channel)]; }

private:
  std::array<OptoCell, 2> cell_{};
  std::array<SidechainFilter, 2> sc_{};
  double peak_ = 0.0;
  bool limit_ = false, linked_ = true;
  double norm0_ = 1.0;
};

}
