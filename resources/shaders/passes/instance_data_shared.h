#pragma once

#include "shader_defines.h"

struct InstanceGPUData {
  float3 position;
  float scale;
  uint32_t mesh_id;
};

struct MeshGPUData {
  uint32_t material_id;
};

struct MaterialGPUData {
  uint32_t albedo_idx;
};

#ifndef __SLANG__
static_assert(sizeof(InstanceGPUData) == 20);
#endif
