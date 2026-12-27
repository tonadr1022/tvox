#pragma once

#include "shader_base.h"

#define DEPTH_REDUCE_GROUP_SIZE 16
#define DEPTH_REDUCE_TILE_SIZE (DEPTH_REDUCE_GROUP_SIZE * 2)
#define DEPTH_REDUCE_MAX_MIPS 6

struct DepthReducePassRoot {
  float2 inv_source_extent;
  float2 max_source_uv;
  uint2 dst_extent;
  uint32 input_tex_id;
  uint32 mip_count;
  uint32 output_tex_ids[DEPTH_REDUCE_MAX_MIPS];
  uint2 padding;
};
