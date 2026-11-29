#pragma once

#include "shader_defines.h"

struct InstanceGPUData {
  float4x4 transform;
  uint32_t mesh_id;
  uint32_t padding[3];
};

struct MeshGPUData {
  uint32_t material_id;
  uint32_t meshlet_base;
  uint32_t meshlet_count;
};

struct MaterialGPUData {
  uint32_t albedo_idx;
};

#ifndef __SLANG__
static_assert(sizeof(InstanceGPUData) == 80);
static_assert(offsetof(InstanceGPUData, mesh_id) == 64);
#endif
