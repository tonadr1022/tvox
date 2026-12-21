#pragma once

#include "NoGraphicsAPIUtility/shader_types.h"
#include "read_ptr_shared.h"

struct ComputeDispatchParams {
  Atomic<uint32> group_count_x;
  uint32 group_count_y;
  uint32 group_count_z;
  uint32 pad;
};

struct InstanceCullPrepPassRoot {
  ComputeDispatchParams* output;
  uint32 paddington[2];
};
