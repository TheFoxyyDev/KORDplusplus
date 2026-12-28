#pragma once

namespace analogpack::fetcore {
class FetAttenuator {
public:
  struct Settings {
    double rSeries = 27e3;
    double rLoad = 0.0;
    double k = 0.01716;
    double s = 0.0295;
    double restAttenuationDb = 1.0;
    double gateShare = 1.0;
    double linShare = 0.5;
    double sourceShare = 0.0;
  };

  void setup(const Settings& s);
  void reset() { node_ = 0.0; }

  double process(double in, double control);

  double gain(double control) const;
  double attenuationDb(double control) const;
  double controlForAttenuation(double db) const;
  double restU() const { return uRest_; }

  struct Current { double id, dId_dU, dId_dVds; };
  Current channel(double u, double vds) const;
  double conductance(double u) const;

  const Settings& settings() const { return set_; }

private:
  double shuntGain(double g) const;

  Settings set_{};
  double uRest_ = 0.0;
  double invS2_ = 1.0, gSeries_ = 0.0, gLoad_ = 0.0;
  double node_ = 0.0;
};

}
