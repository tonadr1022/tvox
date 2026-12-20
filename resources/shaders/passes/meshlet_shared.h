#pragma once

#include "read_ptr_shared.h"
#include <NoGraphicsAPIUtility/shader_types.h>

struct MeshletGPUData {
  uint32 vertex_offset;
  uint32 triangle_offset;
  uint32 vertex_count;
  uint32 triangle_count;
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
