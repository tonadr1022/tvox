#pragma once

#include "instance_data_shared.h"
#include "material_shared.h"
#include "meshlet_shared.h"
#include "read_ptr_shared.h"
#include "vertex_shared.h"

#define MESHLET_TASK_GROUP_SIZE 32
#define MESHLET_MAX_VERTICES 64
#define MESHLET_MAX_TRIANGLES 126

struct MeshletTaskPayload {
  uint32 candidate_ids[MESHLET_TASK_GROUP_SIZE];
};

struct MeshletPassRoot {
  float4x4 view_proj;
  float4 frustum_planes[6];
  ReadPtr<Vertex> vertices;
  ReadPtr<InstanceGPUData> instances;
  ReadPtr<MeshGPUData> meshes;
  ReadPtr<MaterialGPUData> materials;
  ReadPtr<MeshletGPUData> meshlets;
  ReadPtr<uint32> meshlet_vertices;
  ReadPtr<MeshletTriangle> meshlet_triangles;
  ReadPtr<MeshletCandidate> candidates;
  uint32 candidate_count;
  uint32 padding[3];
};

#ifndef __SLANG__
static_assert(sizeof(MeshletPassRoot) == 240);
#endif
