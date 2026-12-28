#pragma once

#include "analogpack/core/Smoother.h"
#include "analogpack/devices/fetcore/FetAttenuator.h"

namespace analogpack::re78 {
inline constexpr double kVoltsPerDb0 = 0.775;
inline constexpr double kHeadroomDb = 18.0;
inline constexpr double kPotScaleDb = 42.0;
inline constexpr double kR3 = 4700.0;
inline constexpr double kR4 = 100e3;
inline constexpr double kC6 = 10e-6;
inline constexpr double kPreampDb = 28.33;
inline constexpr double kR22 = 15e3, kR23 = 91e3;
inline constexpr double kTransformerDb = 3.0;
inline constexpr double kRestAttenuationDb = 3.0;
inline constexpr double kRailVolts = 16.5;
inline constexpr double kVbe = 0.65;

double voltsFullScale();

double potAttenuationDb(double pos);

double potPosition(double attenuationDb);

fetcore::FetAttenuator::Settings fetSettings();

class Channel {
public:
  void prepare(double oversampledRate);
  void reset();
  void setPots(double inputPos, double outputPos);

  double toPreamp(double vIn, double vControl);

  double toOutput(double vPre);

  double reductionDb(double vControl) const;

  double controlForReduction(double db) const;
  double lastOutputVolts() const { return lastOut_; }

private:
  double dt_ = 1.0 / 96000.0;
  fetcore::FetAttenuator fet_;
  Smoother inGain_, outGain_;
  double hpC6A_ = 1.0, hpC6X_ = 0.0, hpC6Y_ = 0.0;
  double coreA_ = 1.0, flux_ = 0.0, coreX_ = 0.0, coreY_ = 0.0;
  double lastOut_ = 0.0;
};

}
