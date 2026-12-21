#pragma once

#include "NoGraphicsAPIUtility/shader_types.h"
#include "instance_data_shared.h"
#include "material_shared.h"
#include "meshlet_shared.h"
#include "read_ptr_shared.h"
#include "vertex_shared.h"

#define MESHLET2_TASK_GROUP_SIZE 32
#define MESHLET2_MAX_VERTICES 64
#define MESHLET2_MAX_TRIANGLES 126

struct MeshletDraw {
  uint32 instance_id;
  uint32 meshlet_idx_in_instance;
};

// TODO: move this out
struct MeshGPUData {
  ReadPtr<MeshletGPUData> meshlets;
  ReadPtr<uint32> meshlet_vertices;
  ReadPtr<MeshletTriangle> meshlet_triangles;
  ReadPtr<Vertex> vertices;
  uint32 material_id;
  uint32 meshlet_count;
};

struct Meshlet2PassRoot {
  float4x4 view_proj;
  ReadPtr<MaterialGPUData> materials;
  ReadPtr<MeshletDraw> meshlet_draws;
  ReadPtr<InstanceGPUData> instances;
  ReadPtr<MeshGPUData> meshes;
};
