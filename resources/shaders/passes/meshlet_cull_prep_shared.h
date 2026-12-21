#pragma once

#include "instance_cull_prep_shared.h"
#include "instance_cull_shared.h"
#include "meshlet_cull_shared.h"

struct ComputeDispatchParams {
  Atomic<uint32> group_count_x;
  uint32 group_count_y;
  uint32 group_count_z;
  uint32 pad;
};

struct MeshletCullPrepPassRoot {
  MeshDispatchParams* output_dispatch;
  VisibleCount* instance_cull_visible_count_output;
  ComputeDispatchParams* meshlet_cull_dispatch;
  uint32 paddington[2];
};
