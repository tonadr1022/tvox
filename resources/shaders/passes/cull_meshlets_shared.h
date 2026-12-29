#pragma once

#include "meshlet_draw_shared.h"

struct InstanceMeshletRange {
  uint32 instance_id;
  uint32 first_meshlet_index;
  uint32 meshlet_count; // At most MESHLET_CULL_THREADS.
  uint32 pad;
};

struct HiZOcclusionParams {
  float4x4 view;
  float4 perspective; // Projection scale (x, y) and the two clip-space Z coefficients.
  uint2 extent;
  uint32 mip_count;
  uint32 texture_index;
  float near_plane;
  uint32 padding[3];
};

struct DeferredMeshletList {
  MeshletInstanceRef* meshlets;
  Atomic<uint32>* count;
};

struct MeshletCullOutput {
  MeshletInstanceRef* visible_meshlets;
  VisibleMeshletCounts* counts;
};

struct CullPrimaryMeshletsRoot {
  HiZOcclusionParams hiz;
  float4 frustum_planes[6];
  float4 camera_position;
  ReadPtr<InstanceGPUData> instances;
  ReadPtr<MeshGPUData> meshes;
  ReadPtr<InstanceMeshletRange> meshlet_ranges;
  ReadPtr<uint32> range_count;
  DeferredMeshletList deferred;
  MeshletCullOutput output;
};

struct RetestDeferredMeshletsRoot {
  HiZOcclusionParams hiz;
  ReadPtr<InstanceGPUData> instances;
  ReadPtr<MeshGPUData> meshes;
  DeferredMeshletList deferred;
  MeshletCullOutput output;
};
