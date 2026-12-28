#include "analogpack/devices/vmcomp/VmCompEffect.h"

#include <utility>

namespace analogpack {
VmCompEffect::VmCompEffect(PluginDescription desc) : VariMuEffect(std::move(desc), varimu::kModelCompressor) {}

}
