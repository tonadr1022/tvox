#pragma once

#include "meshlet_pass_shared.h"

struct MeshletRange {
  uint32 instance_id;
  uint32 meshlet_base_id_in_instance;
  uint32 meshlet_count; // At most MESHLET2_TASK_GROUP_SIZE.
  uint32 pad;
};

struct HiZCullParams {
  float4x4 view;
  float4 perspective; // Projection scale (x, y) and the two clip-space Z coefficients.
  uint2 extent;
  uint32 mip_count;
  uint32 texture_index;
  float near_plane;
  uint32 padding[3];
};

struct DeferredMeshletList {
  MeshletDraw* draws;
  Atomic<uint32>* count;
};

struct MeshletCullOutput {
  MeshletDraw* visible_draws;
  MeshletDrawStats* stats;
};

struct MeshletCullPrimaryPassRoot {
  HiZCullParams hiz;
  float4 frustum_planes[6];
  float4 camera_position;
  ReadPtr<InstanceGPUData> instances;
  ReadPtr<MeshGPUData> meshes;
  ReadPtr<MeshletRange> meshlet_ranges;
  ReadPtr<uint32> range_count;
  DeferredMeshletList deferred;
  MeshletCullOutput output;
};

struct MeshletCullRetestPassRoot {
  HiZCullParams hiz;
  ReadPtr<InstanceGPUData> instances;
  ReadPtr<MeshGPUData> meshes;
  DeferredMeshletList deferred;
  MeshletCullOutput output;
};
