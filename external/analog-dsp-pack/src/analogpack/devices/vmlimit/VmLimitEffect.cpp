#include "analogpack/devices/vmlimit/VmLimitEffect.h"

#include <utility>

namespace analogpack {
VmLimitEffect::VmLimitEffect(PluginDescription desc) : VariMuEffect(std::move(desc), varimu::kModelLimiter) {}

}
