#pragma once

#include <NoGraphicsAPIUtility/shader_types.h>

struct InstanceGPUData {
  float3 position;
  float scale;
  float4 orientation;
  uint32 mesh_id;
  uint32 padding[3];
};

#ifndef __SLANG__
static_assert(sizeof(InstanceGPUData) == 48);
static_assert(offsetof(InstanceGPUData, scale) == 12);
static_assert(offsetof(InstanceGPUData, orientation) == 16);
static_assert(offsetof(InstanceGPUData, mesh_id) == 32);
#endif
