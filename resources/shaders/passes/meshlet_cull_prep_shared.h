#pragma once

#include "instance_cull_prep_shared.h"
#include "meshlet_pass_shared.h"

struct MeshletCullPrepPassRoot {
  MeshletDrawStats* primary_stats;
  MeshletDrawStats* retest_stats;
  Atomic<uint32>* deferred_count;
  uint32* primary_range_count;
  ComputeDispatchParams* primary_dispatch;
  uint32 padding[2];
};

struct MeshletCullPrimaryFinalizePassRoot {
  MeshletDrawStats* stats;
  MeshDispatchArgs* draw_args;
  Atomic<uint32>* deferred_count;
  ComputeDispatchParams* retest_dispatch;
  uint32 draw_batch_count;
  uint32 padding[3];
};

struct MeshletCullRetestFinalizePassRoot {
  MeshletDrawStats* stats;
  MeshDispatchArgs* draw_args;
  uint32 draw_batch_count;
  uint32 padding[3];
};
