#pragma once

#include "shader_base.h"

#define DEPTH_REDUCE_GROUP_SIZE_X 8
#define DEPTH_REDUCE_GROUP_SIZE_Y 8
#define DEPTH_REDUCE_BATCH_MIPS 4

struct DepthReducePassRoot {
  float2 inv_source_extent;
  uint2 destination_extent;
  uint4 output_tex_ids;
  uint32 input_tex_id;
  uint32 padding;
  uint2 source_extent;
};
