#pragma once

#include "analogpack/core/FastMath.h"

#include <algorithm>
#include <cmath>

namespace analogpack {
constexpr float kMinDb = -70.0f;
constexpr float kMaxDb = 6.0f;

inline float dbToGain(float db) { return db <= kMinDb ? 0.0f : fmath::powf(10.0f, db / 20.0f); }

inline float gainToDb(float gain) {
  return gain <= 0.0f ? kMinDb : std::max(kMinDb, 20.0f * fmath::log10f(gain));
}

inline void balanceGains(float pan, float& left, float& right) {
  pan = std::clamp(pan, -1.0f, 1.0f);
  left = pan > 0.0f ? 1.0f - pan : 1.0f;
  right = pan < 0.0f ? 1.0f + pan : 1.0f;
}

inline float faderToDb(float t) {
  t = std::clamp(t, 0.0f, 1.0f);
  return gainToDb(dbToGain(kMaxDb) * t * t * t);
}

inline float dbToFader(float db) {
  if (db <= kMinDb) return 0.0f;
  return std::clamp(std::cbrt(dbToGain(db) / dbToGain(kMaxDb)), 0.0f, 1.0f);
}

}
