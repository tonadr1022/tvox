#pragma once

#include "meshlet_shared.h"
#include "read_ptr_shared.h"
#include <NoGraphicsAPIUtility/shader_types.h>

struct InstanceGPUData {
  float3x4 transform;
  uint32 mesh_id;
  uint32 padding[3];
};

struct MeshGPUData {
  uint32 material_id;
  ReadPtr<MeshletGPUData> meshlets;
  uint32 meshlet_count;
};

#ifndef __SLANG__
static_assert(sizeof(InstanceGPUData) == 64);
static_assert(offsetof(InstanceGPUData, mesh_id) == 48);
#endif
