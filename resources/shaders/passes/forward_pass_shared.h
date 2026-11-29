#pragma once

#include "instance_data_shared.h"
#include "vertex_shared.h"

struct ForwardRoot {
  float4x4 view_proj;
  float* output_result;
  Vertex* vertices;
  InstanceGPUData* instance_data;
  MeshGPUData* mesh_data;
  MaterialGPUData* material_data;
};
