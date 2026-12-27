#include "meshlet_cull_prep_shared.h"
#include "NoGraphicsAPI/shader.slang"

GPU_ROOT(MeshletCullPrepPassRoot, g_root);

uint2 dispatch_grid(uint count) {
  return uint2(min(count, MESHLET_GRID_WIDTH),
               count / MESHLET_GRID_WIDTH + uint(count % MESHLET_GRID_WIDTH != 0));
}

[shader("compute")]
[numthreads(1, 1, 1)]
void cs_main() {
  g_root.state->primary.draw_count.store(0);
  g_root.state->primary.triangle_count.store(0);
  g_root.state->retest.draw_count.store(0);
  g_root.state->retest.triangle_count.store(0);
  g_root.state->deferred_count.store(0);

  const uint range_count = g_root.primary_dispatch->group_count_x.load();
  g_root.state->primary_range_count = range_count;
  const uint2 groups = dispatch_grid(range_count);
  g_root.primary_dispatch->group_count_x.store(groups.x);
  g_root.primary_dispatch->group_count_y = groups.y;
  g_root.primary_dispatch->group_count_z = 1;
}

[shader("compute")]
[numthreads(1, 1, 1)]
void cs_finalize() {
  const bool is_retest = g_root.is_retest != 0;
  const uint visible_count = is_retest ? g_root.state->retest.draw_count.load()
                                       : g_root.state->primary.draw_count.load();
  for (uint batch = 0; batch < g_root.draw_batch_count; ++batch) {
    const uint batch_base = batch * MESHLET_DRAW_BATCH_CAPACITY;
    const uint batch_count =
        min(visible_count - min(visible_count, batch_base), MESHLET_DRAW_BATCH_CAPACITY);
    const uint2 grid = dispatch_grid(batch_count);
    MeshDispatchArgs args = {grid.x, grid.y, 1u, 0u};
    g_root.draw_args[batch] = args;
  }

  if (!is_retest) {
    const uint deferred_count = g_root.state->deferred_count.load();
    const uint groups_needed =
        (deferred_count + MESHLET2_TASK_GROUP_SIZE - 1) / MESHLET2_TASK_GROUP_SIZE;
    const uint2 groups = dispatch_grid(groups_needed);
    g_root.state->retest_groups_x = groups.x;
    g_root.state->retest_groups_y = groups.y;
    g_root.state->retest_groups_z = 1;
  }
}
