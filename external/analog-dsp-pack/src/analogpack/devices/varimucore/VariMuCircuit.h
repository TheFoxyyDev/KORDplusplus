#pragma once

#include "analogpack/core/Vec.h"

#include <array>

namespace analogpack::varimu {
enum Model { kModelCompressor, kModelLimiter };
enum Ratio { kRatio2, kRatio4, kRatio8, kRatio12, kRatioCount };

constexpr double kVoltsPerUnit = 0.7745967 * 1.4142136 * 7.9432823;

struct Controls {
  double inputAttDb = 12.0;
  double vernier = 0.0;
  double outputAttDb = 12.0;
  bool gainHigh = false;
  int ratio = kRatio4;
  bool limiting = true;
  double attack = 0.5;
  double release = 0.5;
  double plateBalance = 0.5;
  double cathodeBalance = 0.5;
};

struct Parts {
  Model model = kModelCompressor;

  double rSource = 600.0, r1 = 300.0;
  double r2 = 20e3, r3 = 6800.0, r4 = 6800.0, r5 = 20e3;

  double supplyV1 = 108.0;
  double r12 = 4700.0, r14 = 4700.0, r13 = 1000.0;
  double r6 = 100.0, r7 = 47.0, r8 = 47.0, r9 = 330.0, r10 = 1000.0, r11 = 330.0;
  double cathodeV1 = 1.65;

  double muHigh = 0.0, muLow = 0.0;
  double muWeight = 1.0;

  double n2 = 0.0;
  double r15 = 20e3, r17 = 20e3;
  double r16 = 2200.0, r19 = 2200.0, r23 = 220e3, r27 = 1.2e6;
  double iq2 = 0.7 / 2200.0;
  double mu2 = 100.0, veff2 = 0.5;
  double r18 = 180e3, r22 = 180e3;

  double iq3 = 11.0 / 330.0 / 2.0;
  double mu3 = 16.5;
  double plateV3 = 295.0, cathodeV3 = 11.0;
  double n3 = 0.0;
  double r30 = 150.0, rLoad = 600.0;
  std::array<double, kRatioCount> tap{0.13, 0.32, 0.60, 1.0};

  double r38 = 82e3, r39 = 47e3, r45 = 20e3, r46 = 6800.0, r47 = 1000.0, c8a = 20e-6;
  double c6 = 0.5e-6, r36 = 220e3;
  double r32 = 10e3, r33 = 25e3, r34 = 5e6, r35 = 270e3, c5 = 0.1e-6;
  double diodePerveance = 3.5e-3;

  double biasResistor(int ratio) const;
  double biasVolts(int ratio) const;
  double attackResistance(double wiper) const;
  double releaseResistance(double wiper) const;
  double commonCathode() const;
  double t1Ratio() const;

  static Parts standard(Model model);
};

class RemoteCutoffTable {
public:
  static constexpr int kSize = 2048;
  static constexpr double kLo = -60.0, kHi = 3.0;
  void build(const Parts& p, double plateResistance, double ownCathode, double k);
  double current(double vgk, double& slope) const;

private:
  std::array<float, kSize> i_{}, g_{};
};

class Channel {
public:
  void prepare(double rate, const Parts& parts);
  void reset();
  void setControls(const Controls& c);

  double process(double volts);

  void control();
  static void controlLinked(Channel& a, Channel& b);

  double controlVolts() const { return vc5_; }
  double cathodeVolts() const { return vk1_; }
  double quiescentCathode() const { return vkq_; }
  double meterReductionDb() const;
  double smallSignalGainDb(double controlVolts) const;
  double meterDbAt(double controlVolts) const;
  double plateVolts() const { return v3_; }
  double biasNode() const { return vb_; }
  const Parts& parts() const { return parts_; }

private:
  struct Hp {
    double a = 0.0, x1 = 0.0, y1 = 0.0;
    double run(double x) {
      const double y = a * (y1 + x - x1);
      x1 = x;
      y1 = y;
      return y;
    }
  };
  struct Core {
    Hp hp;
    double flux = 0.0, leak = 1.0, scale = 0.0, sat = 1.0;
    double run(double x);
  };

  double stageV1(double drive, double& diffOut);
  double solveOutput(double gridDiff);
  using Pair = vec::Double2;
  Pair pairV2(double grid, double feedback, Pair& dPlateDfb) const;
  void buildV2Table();
  double v3Current(double grid, double plate, double& dI) const;
  double cathodeSolve(double ga, double gb);
  void buildTable();
  void applyBalance();
  double cur(int half, double vgk, double& slope) const {
    const double i = tab_.current(vgk, slope);
    slope *= sc_[half];
    return i * sc_[half];
  }
  void updateTiming();

  Parts parts_{};
  Controls ctl_{};
  double dt_ = 1.0 / 192000.0;

  double k1_ = 0.0, rkc_ = 264.0, vkq_ = 0.0;
  double n1_ = 1.0, loTap_ = 0.254, rlA_ = 0.0, rlB_ = 0.0, rlAcA_ = 0.0, rlAcB_ = 0.0;
  double z3_ = 0.0, rl2_ = 0.0, rth_ = 90e3, rpar_ = 0.0, veff3_ = 0.0;
  double secGain_ = 0.0;
  double feedbackShare_ = 0.0, plateShare_ = 0.0, slope3_ = 0.0;
  double c6dt_ = 0.0, c5dt_ = 0.0, diodeOhms_ = 0.0;
  double attackG_ = 0.0, releaseG_ = 0.0;
  RemoteCutoffTable tab_;
  double g0_ = 0.0, sc_[2] = {1.0, 1.0};

  static constexpr int kV2Size = 4096;
  static constexpr double kV2Lo = -80.0, kV2Hi = 80.0;
  std::array<float, kV2Size> v2di_{}, v2gm_{};
  double balPlate_ = -1.0, balCathode_ = -1.0;

  double inGain_ = 0.0, inTarget_ = 0.0, outGain_ = 0.0, outTarget_ = 0.0, smooth_ = 0.0;
  double rAtt_ = 25e3, rRel_ = 5e6, vbTarget_ = 0.0, rbTh_ = 0.0;
  double tap_ = 1.0;

  Core t1_, t2_, t3_;
  double lp_ = 0.0, lpA_ = 0.0;
  double vk1_ = 0.0, v3_ = 0.0, v3Prev_ = 0.0;
  double vc5_ = 0.0, vp_ = 0.0, vb_ = 0.0;
  double u6_ = 0.0, u7_ = 0.0;
  double vkd_[2] = {0.0, 0.0};
};

}
