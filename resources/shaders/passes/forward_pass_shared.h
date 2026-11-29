#pragma once

#include "instance_data_shared.h"
#include "vertex_shared.h"

struct ForwardRoot {
  float4x4 view_proj;
  Vertex* vertices;
  InstanceGPUData* instance_data;
  MeshGPUData* mesh_data;
  MaterialGPUData* material_data;
  uint32_t instance_id;
};
