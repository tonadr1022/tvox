#pragma once

#include "meshlet_pass_shared.h"
#include "read_ptr_shared.h"

struct MeshletRange {
  uint32 instance_id;
  uint32 meshlet_base_id_in_instance;
  uint32 meshlet_count; // 32 or less.
  uint32 pad;
};

struct MeshDispatchParams {
  Atomic<uint32> group_count_x;
  uint32 group_count_y;
  uint32 group_count_z;
  uint32 pad;
};

struct MeshletCullPassRoot {
  float4x4 view_proj;
  float4 frustum_planes[6];
  ReadPtr<InstanceGPUData> instances;
  ReadPtr<MeshletRange> meshlet_ranges;
  ReadPtr<MeshGPUData> meshes;
  MeshletDraw* output_meshlet_draws;
  MeshDispatchParams* meshlet_draw_dispatch_params;
  uint32* pad;
};
