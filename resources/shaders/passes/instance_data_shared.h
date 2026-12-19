#pragma once

#include <NoGraphicsAPIUtility/shader_types.h>

struct InstanceGPUData {
  float3x4 transform;
  uint32 mesh_id;
  uint32 padding[3];
};

struct MeshGPUData {
  uint32 material_id;
  uint32 meshlet_base;
  uint32 meshlet_count;
};

struct MaterialGPUData {
  uint32 albedo_idx;
  uint32 normal_idx;
};

#ifndef __SLANG__
static_assert(sizeof(InstanceGPUData) == 64);
static_assert(offsetof(InstanceGPUData, mesh_id) == 48);
#endif
