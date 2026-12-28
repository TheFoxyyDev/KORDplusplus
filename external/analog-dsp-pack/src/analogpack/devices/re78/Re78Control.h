#pragma once

#include <array>

namespace analogpack::re78 {
inline constexpr double kSupply = 18.0;
inline constexpr double kOpAmpSwing = 16.5;
inline constexpr double kR31 = 6200.0;
inline constexpr double kR32 = 4700.0;
inline constexpr double kR33 = 2700.0;
inline constexpr double kR34 = 1300.0;
inline constexpr double kRn3 = 4700.0;
inline constexpr double kR35 = 1500.0, kR36 = 560.0, kR37 = 910.0;
inline constexpr double kR38 = 270e3;
inline constexpr double kR39 = 18e3;
inline constexpr double kVrefCr10 = 0.6;
inline constexpr double kR42 = 25e3;
inline constexpr double kR44 = 68.0;
inline constexpr double kR43 = 5e6;
inline constexpr double kR45 = 47e3;
inline constexpr double kC37 = 1.0e-6;
inline constexpr double kC31 = 100e-6;

inline constexpr double kGateDcPath = 1e6 + 1e6 + 220e3;

inline constexpr double kDiodeOffset = -0.205;

enum Ratio { k4to1, k8to1, k12to1, k20to1, kRatioCount, kAllButtons = kRatioCount };
inline constexpr std::array<int, kRatioCount> kRatioValue{4, 8, 12, 20};

double rectifierGain(int ratio);

double thresholdVolts(int ratio);

double onsetPeakVolts(int ratio);

inline constexpr double kAttackOffZone = 0.03;
inline constexpr double kAttackOffBelow = 0.02;
inline constexpr double kKnobScale = 7.0;
bool attackOff(double attackPos);

double attackScale(double attackPos);
double attackPosition(double scale);
double releaseScale(double releasePos);
double releasePosition(double scale);
double attackOhms(double attackPos);
double releaseOhms(double releasePos);
double releaseTimeConstant(double releasePos);

struct Controls {
  int ratio = k4to1;
  double attack = 0.5;
  double release = 0.5;
  bool stereo = false;
};

double emitterVolts(double vPre, int ratio, bool attackIsOff);

class ControlVoltage {
public:
  void prepare(double sampleRate);
  void reset();
  void setControls(const Controls& c);

  void step(const double* vPre, int channels);
  double volts(int ch) const { return vc_[static_cast<std::size_t>(ch & 1)]; }

  double emitter(int ch) const { return ve_[static_cast<std::size_t>(ch & 1)]; }

private:
  double dt_ = 1.0 / 96000.0;
  Controls c_{};
  double ra_ = kR44, rd_ = kR45;
  bool off_ = false;
  double rectGain_ = 1.0, threshold_ = 0.0;
  double invRa_ = 0.0, invRd_ = 0.0;
  std::array<double, 2> vc_{}, ve_{};
  std::array<double, 2> hpX_{}, hpY_{};
  double hpA_ = 1.0;
};

}
