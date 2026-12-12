#pragma once

#include "instance_data_shared.h"
#include "vertex_shared.h"

struct ForwardRoot {
  float4x4 view_proj;
  Vertex* vertices;
  InstanceGPUData* instance_data;
  MeshGPUData* mesh_data;
  MaterialGPUData* material_data;
  uint32 instance_id;
  uint32 padding[3];
};

#ifndef __SLANG__
static_assert(sizeof(ForwardRoot) == 112);
#endif
