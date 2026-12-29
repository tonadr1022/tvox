#pragma once

#include "meshlet_draw_shared.h"
#include "math.slang"

void write_batched_meshlet_draw_args(MeshDrawIndirectArgs* draw_args, uint draw_batch_count, uint visible_meshlet_count) {
  for (uint batch = 0; batch < draw_batch_count; ++batch) {
    const uint batch_base = batch * MESHLET_DRAW_BATCH_CAPACITY;
    const uint batch_count =
        min(visible_meshlet_count - min(visible_meshlet_count, batch_base), MESHLET_DRAW_BATCH_CAPACITY);
    const uint2 grid = dispatch_grid(batch_count, MESHLET_DISPATCH_GRID_WIDTH);
    MeshDrawIndirectArgs args = {grid.x, grid.y, 1u, 0u};
    draw_args[batch] = args;
  }
}
