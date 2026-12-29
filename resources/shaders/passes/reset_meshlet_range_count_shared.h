#pragma once

#include "shader_base.h"

struct ComputeIndirectArgs {
  Atomic<uint32> group_count_x;
  uint32 group_count_y;
  uint32 group_count_z;
  uint32 pad;
};

struct ResetMeshletRangeCountRoot {
  ComputeIndirectArgs* primary_cull_dispatch_args;
  uint32 padding[2];
};
