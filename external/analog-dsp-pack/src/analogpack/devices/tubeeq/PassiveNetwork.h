#pragma once

#include <array>
#include <complex>

namespace analogpack::tubeeq {
inline constexpr int kLowFreqCount = 4;
inline constexpr int kHighFreqCount = 7;
inline constexpr int kHighAttenFreqCount = 3;

int lowFreqHz(int index);
int highFreqKhz(int index);
int highAttenFreqKhz(int index);

struct Controls {
  int lowFreq = 2;
  double lowBoost = 0.0, lowAtten = 0.0;
  int highFreq = 4;
  double highBoost = 0.0, bandwidth = 0.5;
  int highAttenFreq = 1;
  double highAtten = 0.0;
};

double audioTaper(double position);

struct NetworkState {
  std::array<double, 5> j{};
};

class PassiveNetwork {
public:
  static constexpr int kReactive = 5;

  void setSampleRate(double sampleRate) { sampleRate_ = sampleRate; }

  void configure(const Controls& controls);
  const Controls& controls() const { return controls_; }

  double process(NetworkState& s, double x) const;

  static std::complex<double> analogResponse(const Controls& controls, double hz);

  static double flatGain();

private:
  double sampleRate_ = 48000.0;
  Controls controls_;

  std::array<double, kReactive * kReactive> a_{};
  std::array<double, kReactive> b_{}, c_{};
  double d_ = 0.0;
  std::array<double, kReactive> g_{};
  std::array<bool, kReactive> inductor_{};
};

}
