#pragma once

#include "instance_data_shared.h"
#include "meshlet_shared.h"
#include <type_traits>

namespace gfx {

// Non-owning GPU addresses, valid for the lifetime of the renderer's geometry heap.
struct StaticModel {
  const MaterialGPUData* materials;
  const MeshletCandidate* candidates;
  uint32 candidate_count;
};

static_assert(std::is_trivial_v<StaticModel> && std::is_standard_layout_v<StaticModel>);

} // namespace gfx
