#pragma once

#include "analogpack/eq/EqModel.h"
#include "analogpack/eq/parts/AnalogNet.h"

#include <array>
#include <cstdint>
#include <memory>

namespace analogpack::channeleq::parts {
inline constexpr int kMaxStages = 8;
inline constexpr double kVoltsPerUnit = 8.6856;

struct NetCircuit {
  int stages = 1;
  int controls = 0;
  bool (*build)(int stage, const double* positions, AnalogNet& net) = nullptr;
  std::uint32_t (*uses)(int stage) = nullptr;
  std::uint32_t switches = 0;
  double gain = 1.0;
};

std::unique_ptr<Kernel> makeNetKernel(const NetCircuit& circuit, const KernelSetup& setup);

class NetResponse {
public:
  explicit NetResponse(const NetCircuit& circuit) : circuit_(circuit) {}
  void operator()(const float* positions, const double* hz, int count, double* db);

private:
  static constexpr int kPoints = 1024;
  struct Stage {
    bool valid = false;
    std::array<float, kMaxControls> key{};
    std::array<double, kPoints> power{};
  };
  void chunk(const float* positions, const double* hz, int count, double* db);
  const NetCircuit& circuit_;
  int count_ = 0;
  std::array<double, kPoints> hz_{};
  std::array<Stage, kMaxStages> stage_{};
};

}
