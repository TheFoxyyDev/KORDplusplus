#include "analogpack/devices/re78/Re78Control.h"

#include <algorithm>
#include <cmath>

namespace analogpack::re78 {
namespace {
double parallel(double a, double b) { return a * b / (a + b); }

double rectifierInput(int ratio) {
  switch (ratio) {
    case k8to1: return parallel(kR31, kR32);
    case k12to1: return parallel(kR31, kR33);
    case k20to1: return parallel(kR31, kR34);
    case kAllButtons: return parallel(parallel(parallel(kR31, kR32), kR33), kR34);
    default: return kR31;
  }
}

double dividerVolts(int ratio) {
  const double total = kR35 + kR36 + kR37;
  switch (ratio) {
    case k8to1: return kSupply * kR37 / total;
    case k12to1: return kSupply * (kR36 + kR37) / total;
    case k20to1:
    case kAllButtons: return kSupply;
    default: return -1.0;
  }
}

}

double rectifierGain(int ratio) { return kRn3 / rectifierInput(std::clamp(ratio, 0, static_cast<int>(kAllButtons))); }

double thresholdVolts(int ratio) {
  ratio = std::clamp(ratio, 0, static_cast<int>(kAllButtons));

  double current = (kSupply - kVrefCr10) / kR38;
  const double tap = dividerVolts(ratio);
  if (tap > kVrefCr10) current += (tap - kVrefCr10) / kR39;
  return kRn3 * current;
}

double onsetPeakVolts(int ratio) { return (thresholdVolts(ratio) - kDiodeOffset) / rectifierGain(ratio); }

bool attackOff(double attackPos) { return attackPos < kAttackOffBelow; }

double attackScale(double attackPos) {
  return kKnobScale * std::clamp((attackPos - kAttackOffZone) / (1.0 - kAttackOffZone), 0.0, 1.0);
}
double attackPosition(double scale) {
  return kAttackOffZone + (1.0 - kAttackOffZone) * std::clamp(scale / kKnobScale, 0.0, 1.0);
}
double releaseScale(double releasePos) { return kKnobScale * std::clamp(releasePos, 0.0, 1.0); }
double releasePosition(double scale) { return std::clamp(scale / kKnobScale, 0.0, 1.0); }

double attackOhms(double attackPos) {
  const double p = std::clamp((attackPos - kAttackOffZone) / (1.0 - kAttackOffZone), 0.0, 1.0);
  return kR42 * (1.0 - p) + kR44;
}

double releaseOhms(double releasePos) {
  const double p = std::clamp(releasePos, 0.0, 1.0);
  return kR43 * (1.0 - p) + kR45;
}

double releaseTimeConstant(double releasePos) {
  return parallel(releaseOhms(releasePos), kGateDcPath) * kC37;
}

double emitterVolts(double vPre, int ratio, bool attackIsOff) {
  if (attackIsOff) return 0.0;
  const double v = rectifierGain(ratio) * std::fabs(vPre) - thresholdVolts(ratio) + kDiodeOffset;
  return std::clamp(v, 0.0, kOpAmpSwing);
}

void ControlVoltage::prepare(double sampleRate) {
  dt_ = 1.0 / std::max(1.0, sampleRate);
  setControls(c_);
  reset();
}

void ControlVoltage::reset() {
  vc_ = {};
  ve_ = {};
  hpX_ = {};
  hpY_ = {};
}

void ControlVoltage::setControls(const Controls& c) {
  c_ = c;
  c_.ratio = std::clamp(c_.ratio, 0, static_cast<int>(kAllButtons));
  off_ = attackOff(c_.attack);
  ra_ = attackOhms(c_.attack);
  rd_ = parallel(releaseOhms(c_.release) + ra_, kGateDcPath);
  const double rc = kC31 * rectifierInput(c_.ratio);
  hpA_ = rc / (rc + dt_);
  rectGain_ = rectifierGain(c_.ratio);
  threshold_ = thresholdVolts(c_.ratio);
  invRa_ = 1.0 / ra_;
  invRd_ = 1.0 / rd_;
}

void ControlVoltage::step(const double* vPre, int channels) {
  const int n = std::clamp(channels, 1, 2);
  for (int c = 0; c < n; ++c) {
    const auto i = static_cast<std::size_t>(c);
    hpY_[i] = hpA_ * (hpY_[i] + vPre[c] - hpX_[i]);
    hpX_[i] = vPre[c];

    ve_[i] = off_ ? 0.0 : std::clamp(rectGain_ * std::fabs(hpY_[i]) - threshold_ + kDiodeOffset, 0.0, kOpAmpSwing);
  }

  const double cOverDt = kC37 / dt_;
  if (c_.stereo && n == 2) {
    const double v0 = vc_[0];
    double g = 2.0 * cOverDt + 2.0 * invRd_, j = 2.0 * cOverDt * v0;
    for (int c = 0; c < 2; ++c)
      if (ve_[static_cast<std::size_t>(c)] > v0) {
        g += invRa_;
        j += ve_[static_cast<std::size_t>(c)] / ra_;
      }
    vc_[0] = vc_[1] = j / g;
    return;
  }
  for (int c = 0; c < n; ++c) {
    const auto i = static_cast<std::size_t>(c);
    double g = cOverDt + invRd_, j = cOverDt * vc_[i];
    if (ve_[i] > vc_[i]) {
      g += invRa_;
      j += ve_[i] / ra_;
    }
    vc_[i] = j / g;
  }
  if (n == 1) vc_[1] = vc_[0];
}

}
