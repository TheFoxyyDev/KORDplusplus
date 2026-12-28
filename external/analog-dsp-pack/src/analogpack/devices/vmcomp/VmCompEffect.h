#pragma once

#include "analogpack/host/FactoryPreset.h"
#include "analogpack/devices/varimucore/VariMuEffect.h"

#include <vector>

namespace analogpack {
class VmCompEffect : public VariMuEffect {
public:
  static constexpr const char* kPluginId = "builtin:vmcomp";
  explicit VmCompEffect(PluginDescription desc);
  static std::vector<FactoryPreset> factoryPresets();
};

}
