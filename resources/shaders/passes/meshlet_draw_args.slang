#pragma once

#include "meshlet_pass_shared.h"
#include "math.slang"

void write_meshlet_draw_args(MeshDispatchArgs* draw_args, uint draw_batch_count, uint visible_count) {
  for (uint batch = 0; batch < draw_batch_count; ++batch) {
    const uint batch_base = batch * MESHLET_DRAW_BATCH_CAPACITY;
    const uint batch_count =
        min(visible_count - min(visible_count, batch_base), MESHLET_DRAW_BATCH_CAPACITY);
    const uint2 grid = dispatch_grid(batch_count, MESHLET_GRID_WIDTH);
    MeshDispatchArgs args = {grid.x, grid.y, 1u, 0u};
    draw_args[batch] = args;
  }
}
