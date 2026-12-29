#pragma once

#include "instance_data_shared.h"
#include "material_shared.h"
#include "meshlet_shared.h"
#include "shader_base.h"
#include "vertex_shared.h"

#define MESHLET2_TASK_GROUP_SIZE 64
#define MESHLET_MESH_GROUP_SIZE 64
#define MESHLET2_MAX_VERTICES 64
#define MESHLET2_MAX_TRIANGLES 126
#define MESHLET_GRID_WIDTH 1024
#define MESHLET_DRAW_BATCH_CAPACITY (MESHLET_GRID_WIDTH * 256)

struct MeshletDraw {
  uint32 instance_id;
  uint32 meshlet_idx_in_instance;
};

struct MeshDispatchArgs {
  uint32 group_count_x;
  uint32 group_count_y;
  uint32 group_count_z;
  uint32 padding;
};

struct MeshletDrawStats {
  Atomic<uint32> draw_count;
  Atomic<uint32> triangle_count;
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
  ReadPtr<MeshletDrawStats> stats;
  uint32 draw_base;
  uint32 padding;
};

#ifndef __SLANG__
static_assert(offsetof(MeshDispatchArgs, group_count_z) == 8);
static_assert(sizeof(MeshDispatchArgs) == 16);
#endif
