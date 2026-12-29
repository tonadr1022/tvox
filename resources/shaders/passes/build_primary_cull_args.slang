#include "meshlet_cull_args_shared.h"
#include "batched_meshlet_draw_args.slang"
#include "NoGraphicsAPI/shader.slang"

GPU_ROOT(BuildPrimaryCullArgsRoot, g_root);

[shader("compute")]
[numthreads(1, 1, 1)]
void cs_build_primary_cull_args() {
  const uint visible_meshlet_count = g_root.counts->meshlet_count.load();
  write_batched_meshlet_draw_args(g_root.draw_args, g_root.draw_batch_count, visible_meshlet_count);

  const uint deferred_count = g_root.deferred_count->load();
  const uint retest_group_count = divide_round_up(deferred_count, MESHLET_CULL_THREADS);
  const uint2 groups = dispatch_grid(retest_group_count, MESHLET_DISPATCH_GRID_WIDTH);
  g_root.retest_cull_dispatch_args->group_count_x.store(groups.x);
  g_root.retest_cull_dispatch_args->group_count_y = groups.y;
  g_root.retest_cull_dispatch_args->group_count_z = 1;
}
