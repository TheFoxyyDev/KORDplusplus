#pragma once

namespace analogpack::channeleq::parts {
struct OpAmp {
  double unityHz = 10e6;
  double gain = 1e5;
  double slew = 1e7;
  double ohms = 50.0;
  double drop = 1.5;
  double knee = 0.4;
  double inputOhms = 1e5;
  double noiseVolts = 4e-9;
  double noiseAmps = 0.6e-12;
};

constexpr OpAmp ne5534(double compPf) {
  return {.unityHz = 764e6 / (12.73 + compPf), .gain = 1e5, .slew = 245e6 / (18.9 + compPf), .ohms = 21.0, .drop = 1.45,
          .knee = 0.4, .inputOhms = 1e5, .noiseVolts = 4e-9, .noiseAmps = 0.6e-12};
}

constexpr OpAmp opamp2520() {
  return {.unityHz = 50e6, .gain = 3.2e5, .slew = 2.8e6, .ohms = 5.0, .drop = 2.5, .knee = 0.6,
          .inputOhms = 10e6, .noiseVolts = 3.5e-9};
}

constexpr OpAmp ha4741() {
  return {.unityHz = 3.5e6, .gain = 1e5, .slew = 1.6e6, .ohms = 300.0, .drop = 0.9, .knee = 0.4, .inputOhms = 5e5,
          .noiseVolts = 9e-9, .noiseAmps = 0.4e-12};
}

}
