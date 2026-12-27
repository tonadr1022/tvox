#pragma once

#include "instance_cull_prep_shared.h"
#include "meshlet_cull_shared.h"

struct MeshletCullPrepPassRoot {
  MeshletCullState* state;
  ComputeDispatchParams* primary_dispatch;
  MeshDispatchArgs* draw_args;
  uint32 draw_batch_count;
  uint32 is_retest;
};
