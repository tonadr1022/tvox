#pragma once

#include "shader_base.h"

#define MESHLET_TASK_GROUP_SIZE 32
#define MESHLET_MAX_VERTICES 64
#define MESHLET_MAX_TRIANGLES 126

struct MeshletGPUData {
  uint32 vertex_offset;
  uint32 triangle_offset;
  uint32 packed_counts;    // low 16 bits: vertex_count, high 16 bits: triangle_count
  uint32 cone_axis_cutoff; // 4 packed int8 snorm: [axis.x, axis.y, axis.z, cutoff]
  float4 center_radius;
};

struct MeshletTriangle {
  uint32 x;
  uint32 y;
  uint32 z;
};

struct MeshletCandidate {
  uint32 instance_id;
  ReadPtr<MeshletGPUData> meshlet;
};

#ifndef __SLANG__
static_assert(sizeof(MeshletGPUData) == 32);
static_assert(sizeof(MeshletTriangle) == 12);
static_assert(sizeof(MeshletCandidate) == 16);
#endif
