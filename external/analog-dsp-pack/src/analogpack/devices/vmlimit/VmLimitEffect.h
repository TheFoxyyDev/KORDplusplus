#pragma once

#include "analogpack/devices/varimucore/VariMuEffect.h"

namespace analogpack {
class VmLimitEffect : public VariMuEffect {
public:
  static constexpr const char* kPluginId = "builtin:vmlimit";
  explicit VmLimitEffect(PluginDescription desc);
};

}
