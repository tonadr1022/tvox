#pragma once

#include "NoGraphicsAPIUtility/shader_types.h"
#include "read_ptr_shared.h"

struct MeshletCullPrepPassRoot {
  Atomic<uint32>* group_count;
  uint2 paddington;
};
