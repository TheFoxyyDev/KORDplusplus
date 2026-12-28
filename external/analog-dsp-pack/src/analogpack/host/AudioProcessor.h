#pragma once
// Minimal host interface the devices are written against. You do not need this header from outside:
// use analogpack/AnalogPack.h.

#include "analogpack/core/AudioBuffer.h"

#include <cmath>
#include <limits>
#include <string>
#include <utility>

namespace analogpack {

struct PluginDescription {
  std::string id;
  std::string name;
};

struct ProcessSetup {
  double sampleRate = 48000.0;
  int maxBlockFrames = 2048;
};

struct ProcessContext {
  AudioBuffer& audio;                      // processed in place
  const AudioBuffer* sidechain = nullptr;  // optional key input, same length as audio
};

struct ParameterInfo {
  std::string id;             // stable, never change: sessions refer to it
  std::string name;
  std::string unit;
  float defaultValue = 0.0f;  // normalised 0..1
  int steps = 0;              // 0 = continuous, 2 = switch, n = n positions
};

struct MeterInfo {
  std::string id;
  std::string name;
  std::string unit;
  float minValue = 0.0f;
  float maxValue = 1.0f;
  bool fromTop = false;
};

class AudioProcessor {
public:
  virtual ~AudioProcessor() = default;
  virtual const PluginDescription& description() const = 0;
  virtual void prepare(const ProcessSetup& setup) = 0;
  virtual void process(ProcessContext& ctx) = 0;
  virtual void reset() {}

  virtual int parameterCount() const { return 0; }
  virtual ParameterInfo parameterInfo(int) const { return {}; }
  virtual float parameter(int) const { return 0.0f; }
  virtual void writeParameter(int, float) {}
  virtual std::string parameterText(int index) const {
    const ParameterInfo info = parameterInfo(index);
    char b[48];
    std::snprintf(b, sizeof b, "%.0f %%", static_cast<double>(parameter(index)) * 100.0);
    return b;
  }
  virtual float parameterValueAt(int, float) const { return std::numeric_limits<float>::quiet_NaN(); }

  virtual int latencyFrames() const { return 0; }
  virtual int tailFrames() const { return 0; }
  virtual bool acceptsSidechain() const { return false; }

  virtual int meterCount() const { return 0; }
  virtual MeterInfo meterInfo(int) const { return {}; }
  virtual float meterValue(int) const { return 0.0f; }
  virtual bool frequencyResponse(const float*, float*, int) const { return false; }
};

}  // namespace analogpack
