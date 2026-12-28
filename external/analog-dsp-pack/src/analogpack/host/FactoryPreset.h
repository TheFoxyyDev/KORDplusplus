#pragma once
// Factory preset as the panel shows it: parameter id -> displayed text ("-24.0 dB", "4:1", "On").

#include <utility>
#include <vector>

namespace analogpack {

struct FactoryPreset {
  const char* group = "";
  const char* name = "";
  std::vector<std::pair<const char*, const char*>> values;
  const char* note = "";
};

}  // namespace analogpack
