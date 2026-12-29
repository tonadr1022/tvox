#pragma once

#include "shader_base.h"

#define HIZ_REDUCTION_GROUP_WIDTH 16
#define HIZ_OUTPUT_TILE_WIDTH (HIZ_REDUCTION_GROUP_WIDTH * 2)
#define HIZ_MIPS_PER_DISPATCH 6

struct BuildHiZPyramidRoot {
  float2 inverse_first_mip_extent;
  uint2 first_mip_extent;
  uint32 source_depth_texture_index;
  uint32 mip_count;
  uint32 output_mip_texture_indices[HIZ_MIPS_PER_DISPATCH];
};
