#include "meshlet_cull_prep_shared.h"
#include "meshlet_draw_args.slang"
#include "NoGraphicsAPI/shader.slang"

GPU_ROOT(MeshletCullPrimaryFinalizePassRoot, g_root);

[shader("compute")]
[numthreads(1, 1, 1)]
void cs_finalize_primary() {
  const uint visible_count = g_root.stats->draw_count.load();
  write_meshlet_draw_args(g_root.draw_args, g_root.draw_batch_count, visible_count);

  const uint deferred_count = g_root.deferred_count->load();
  const uint groups_needed = divide_round_up(deferred_count, MESHLET2_TASK_GROUP_SIZE);
  const uint2 groups = dispatch_grid(groups_needed, MESHLET_GRID_WIDTH);
  g_root.retest_dispatch->group_count_x.store(groups.x);
  g_root.retest_dispatch->group_count_y = groups.y;
  g_root.retest_dispatch->group_count_z = 1;
}
