#pragma once

#include "shader_base.h"

#define DEPTH_REDUCE_GROUP_SIZE 16
#define DEPTH_REDUCE_TILE_SIZE (DEPTH_REDUCE_GROUP_SIZE * 2)
#define DEPTH_REDUCE_MAX_MIPS 6

struct DepthReducePassRoot {
  float2 inv_dst_extent;
  uint2 dst_extent;
  uint32 input_tex_id;
  uint32 mip_count;
  uint32 output_tex_ids[DEPTH_REDUCE_MAX_MIPS];
};
