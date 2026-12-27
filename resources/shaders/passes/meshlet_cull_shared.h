#pragma once

#include "meshlet_pass_shared.h"

struct MeshletRange {
  uint32 instance_id;
  uint32 meshlet_base_id_in_instance;
  uint32 meshlet_count; // 32 or less.
  uint32 pad;
};

struct MeshletCullState {
  MeshletDrawStats primary;
  MeshletDrawStats retest;
  uint32 retest_groups_x;
  uint32 retest_groups_y;
  uint32 retest_groups_z;
  Atomic<uint32> deferred_count;
  uint32 primary_range_count;
  uint32 padding[3];
};

struct HiZCullParams {
  float4x4 view;
  float4 perspective; // Projection scale (x, y) and the two clip-space Z coefficients.
  uint2 extent;
  uint2 active_extent;
  uint32 mip_count;
  uint32 texture_index;
  float near_plane;
  uint32 padding;
  float2 uv_scale;
  uint2 padding2;
};

struct MeshletCullPassRoot {
  HiZCullParams hiz;
  float4 frustum_planes[6];
  float4 camera_position;
  ReadPtr<InstanceGPUData> instances;
  ReadPtr<MeshletRange> meshlet_ranges;
  ReadPtr<MeshGPUData> meshes;
  MeshletDraw* visible_draws;
  MeshletDraw* deferred_draws;
  MeshletCullState* state;
};

#ifndef __SLANG__
static_assert(offsetof(MeshletCullState, retest_groups_x) == 16);
static_assert(sizeof(MeshletCullState) == 48);
#endif
