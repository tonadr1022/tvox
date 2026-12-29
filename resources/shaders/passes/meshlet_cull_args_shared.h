#pragma once

#include "meshlet_draw_shared.h"
#include "reset_meshlet_range_count_shared.h"

struct PrepareMeshletCullingRoot {
  VisibleMeshletCounts* primary_counts;
  VisibleMeshletCounts* retest_counts;
  Atomic<uint32>* deferred_count;
  uint32* primary_range_count;
  ComputeIndirectArgs* primary_cull_dispatch_args;
  uint32 padding[2];
};

struct BuildPrimaryCullArgsRoot {
  VisibleMeshletCounts* counts;
  MeshDrawIndirectArgs* draw_args;
  Atomic<uint32>* deferred_count;
  ComputeIndirectArgs* retest_cull_dispatch_args;
  uint32 draw_batch_count;
  uint32 padding[3];
};

struct BuildRetestDrawArgsRoot {
  VisibleMeshletCounts* counts;
  MeshDrawIndirectArgs* draw_args;
  uint32 draw_batch_count;
  uint32 padding[3];
};
