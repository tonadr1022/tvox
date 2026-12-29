#pragma once

#include "instance_data_shared.h"
#include "material_shared.h"
#include "meshlet_shared.h"
#include "shader_base.h"
#include "vertex_shared.h"

#define MESHLET_CULL_THREADS 64
#define MESHLET_DRAW_THREADS 64
#define MESHLET_DISPATCH_GRID_WIDTH 1024
#define MESHLET_DRAW_BATCH_CAPACITY (MESHLET_DISPATCH_GRID_WIDTH * 256)

struct MeshletInstanceRef {
  uint32 instance_id;
  uint32 meshlet_index;
};

struct MeshDrawIndirectArgs {
  uint32 group_count_x;
  uint32 group_count_y;
  uint32 group_count_z;
  uint32 padding;
};

struct VisibleMeshletCounts {
  Atomic<uint32> meshlet_count;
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

struct DrawVisibleMeshletsRoot {
  float4x4 view_proj;
  ReadPtr<MaterialGPUData> materials;
  ReadPtr<MeshletInstanceRef> visible_meshlets;
  ReadPtr<InstanceGPUData> instances;
  ReadPtr<MeshGPUData> meshes;
  ReadPtr<VisibleMeshletCounts> counts;
  uint32 first_visible_meshlet_index;
  uint32 padding;
};

#ifndef __SLANG__
static_assert(offsetof(MeshDrawIndirectArgs, group_count_z) == 8);
static_assert(sizeof(MeshDrawIndirectArgs) == 16);
#endif
