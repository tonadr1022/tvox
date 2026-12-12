#pragma once

#include "instance_data_shared.h"
#include "meshlet_shared.h"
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
  Vertex* vertices;
  InstanceGPUData* instances;
  MeshGPUData* meshes;
  MaterialGPUData* materials;
  MeshletGPUData* meshlets;
  uint32* meshlet_vertices;
  MeshletTriangle* meshlet_triangles;
  MeshletCandidate* candidates;
  uint32 candidate_count;
  uint32 padding[3];
};

#ifndef __SLANG__
static_assert(sizeof(MeshletPassRoot) == 240);
#endif
