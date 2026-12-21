#pragma once

#include "instance_data_shared.h"
#include "material_shared.h"
#include "meshlet_pass_shared.h"
#include "shader_base.h"
#include "vertex_shared.h"

struct ForwardRoot {
  float4x4 view_proj;
  ReadPtr<Vertex> vertices;
  ReadPtr<InstanceGPUData> instance_data;
  ReadPtr<MeshGPUData> mesh_data;
  ReadPtr<MaterialGPUData> material_data;
  uint32 instance_id;
  uint32 padding[3];
};

#ifndef __SLANG__
static_assert(sizeof(ForwardRoot) == 112);
#endif
