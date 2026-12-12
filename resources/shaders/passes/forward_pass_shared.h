#pragma once

#include "instance_data_shared.h"
#include "read_ptr_shared.h"
#include "vertex_shared.h"

struct ForwardRoot {
  float4x4 view_proj;
  TVOX_READ_PTR(Vertex) vertices;
  TVOX_READ_PTR(InstanceGPUData) instance_data;
  TVOX_READ_PTR(MeshGPUData) mesh_data;
  TVOX_READ_PTR(MaterialGPUData) material_data;
  uint32 instance_id;
  uint32 padding[3];
};

#ifndef __SLANG__
static_assert(sizeof(ForwardRoot) == 112);
#endif
