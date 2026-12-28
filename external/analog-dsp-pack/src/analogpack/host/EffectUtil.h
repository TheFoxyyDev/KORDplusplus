#pragma once

#include "analogpack/core/FastMath.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace analogpack::fx {
inline float logMap(float n, float lo, float hi) { return lo * fmath::powf(hi / lo, std::clamp(n, 0.0f, 1.0f)); }
inline float logUnmap(float v, float lo, float hi) {
  return std::clamp(fmath::logf(std::max(v, lo) / lo) / fmath::logf(hi / lo), 0.0f, 1.0f);
}

inline float linMap(float n, float lo, float hi) { return lo + (hi - lo) * std::clamp(n, 0.0f, 1.0f); }
inline float linUnmap(float v, float lo, float hi) { return std::clamp((v - lo) / (hi - lo), 0.0f, 1.0f); }

inline int stepIndex(float n, int steps) {
  return std::clamp(static_cast<int>(std::lround(n * static_cast<float>(steps - 1))), 0, steps - 1);
}
inline float stepValue(int index, int steps) { return static_cast<float>(index) / static_cast<float>(steps - 1); }

inline std::string formatHz(float hz) {
  char buf[32];
  if (hz >= 10000.0f) std::snprintf(buf, sizeof buf, "%.1f kHz", static_cast<double>(hz) / 1000.0);
  else if (hz >= 1000.0f) std::snprintf(buf, sizeof buf, "%.2f kHz", static_cast<double>(hz) / 1000.0);
  else if (hz >= 100.0f) std::snprintf(buf, sizeof buf, "%.0f Hz", static_cast<double>(hz));
  else std::snprintf(buf, sizeof buf, "%.1f Hz", static_cast<double>(hz));
  return buf;
}

inline std::string formatDb(float db, bool sign = true) {
  char buf[32];
  if (std::fabs(db) < 0.05f) return "0.0 dB";
  std::snprintf(buf, sizeof buf, sign ? "%+.1f dB" : "%.1f dB", static_cast<double>(db));
  return buf;
}

inline std::string formatMs(float ms) {
  char buf[32];
  if (ms >= 1000.0f) std::snprintf(buf, sizeof buf, "%.2f s", static_cast<double>(ms) / 1000.0);
  else if (ms >= 100.0f) std::snprintf(buf, sizeof buf, "%.0f ms", static_cast<double>(ms));
  else if (ms >= 10.0f) std::snprintf(buf, sizeof buf, "%.1f ms", static_cast<double>(ms));
  else std::snprintf(buf, sizeof buf, "%.2f ms", static_cast<double>(ms));
  return buf;
}

inline std::string formatPercent(float fraction) {
  char buf[32];
  std::snprintf(buf, sizeof buf, "%.0f %%", static_cast<double>(fraction) * 100.0);
  return buf;
}

inline std::string formatNumber(float v, int decimals = 2) {
  char buf[32];
  std::snprintf(buf, sizeof buf, "%.*f", decimals, static_cast<double>(v));
  return buf;
}

inline std::string formatOnOff(float n) { return n > 0.5f ? "On" : "Off"; }

inline void dryWet(float mix, float& dry, float& wet) {
  mix = std::clamp(mix, 0.0f, 1.0f);
  dry = std::min(1.0f, 2.0f * (1.0f - mix));
  wet = std::min(1.0f, 2.0f * mix);
}

}
