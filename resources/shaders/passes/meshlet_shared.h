#pragma once

#include "shader_defines.h"

struct MeshletGPUData {
  uint32_t vertex_offset;
  uint32_t triangle_offset;
  uint32_t vertex_count;
  uint32_t triangle_count;
  float4 center_radius;
};

struct MeshletTriangle {
  uint32_t x;
  uint32_t y;
  uint32_t z;
};

struct MeshletCandidate {
  uint32_t instance_id;
  uint32_t meshlet_id;
};

#ifndef __SLANG__
static_assert(sizeof(MeshletGPUData) == 32);
static_assert(sizeof(MeshletTriangle) == 12);
static_assert(sizeof(MeshletCandidate) == 8);
#endif
