#pragma once

#include "analogpack/eq/parts/OpAmp.h"

#include <array>
#include <cstdint>

namespace analogpack::channeleq::parts {
inline constexpr int kMaxNodes = 40;
inline constexpr int kMaxOpAmps = 6;
inline constexpr int kMaxStates = 24;
inline constexpr int kGround = 0;

class AnalogNet {
public:

  explicit AnalogNet(std::uint32_t seed = 0) : seed_(seed) {}

  int node();
  void r(int a, int b, double ohms);
  void c(int a, int b, double farads);
  void closed(int a, int b, bool on, double onOhms = 0.05, double offOhms = 1e9);

  void pot(int a, int wiper, int b, double ohms, double position, double endOhms = 1.0);

  void pot(int a, int wiper, int b, int tap, double ohms, double position, double endOhms = 1.0);
  int opamp(int plus, int minus, const OpAmp& type, double supplyVolts);
  int follower(int plus, const OpAmp& type, double supplyVolts);
  int input(double sourceOhms);
  void output(int at) { out_ = at; }

private:
  friend struct StateSpace;
  struct Amp {
    int plus, minus, out;
    OpAmp type;
    double supply;
  };
  double spread(double range);
  std::uint32_t seed_;
  int nodes_ = 1, amps_ = 0, in_ = -1, out_ = -1;
  double source_ = 1.0;
  std::array<std::array<double, kMaxNodes>, kMaxNodes> g_{}, c_{};
  std::array<Amp, kMaxOpAmps> amp_{};
};

struct StateSpace {
  int n = 0, amps = 0;
  double a[kMaxStates][kMaxStates];
  double b[kMaxStates], c[kMaxStates], d = 0.0;
  std::array<double, kMaxOpAmps> limit{}, knee{}, slew{};
  explicit StateSpace(const AnalogNet& net);
};

class Response {
public:
  explicit Response(const StateSpace& s);
  double power(double hz) const;
  void power(const double* hz, int count, double* out) const;

private:
  template <typename V, typename M>
  void several(const double* hz, double* out) const;
  void four(const double* hz, double* out) const;
  int n_;
  double h_[kMaxStates][kMaxStates], b_[kMaxStates], c_[kMaxStates], d_;
};

struct Hold {
  static constexpr int kTaps = 6;
  std::array<double, kTaps> beta{}, gamma{};
  explicit Hold(int oversampling);
};

struct Step {
  static constexpr int kRows = kMaxStates + 1, kColumns = kMaxStates + 3;
  int n = 0, amps = 0;
  double m[kColumns][kRows];
  double push[kMaxOpAmps][kRows];
  std::array<double, kMaxOpAmps> limit{}, knee{}, rise{};
  std::uint32_t ampColumns = 0;
  void build(const StateSpace& s, double seconds);
};

}
