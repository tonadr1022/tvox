#pragma once

#include "instance_data_shared.h"
#include "vertex_shared.h"

struct ForwardRoot {
  float4x4 view_proj;
  float* output_result;
  Vertex* vertices;
  uint32_t albedo_idx;
  InstanceGPUData* instance_data;
};
