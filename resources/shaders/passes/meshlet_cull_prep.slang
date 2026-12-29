#include "meshlet_cull_prep_shared.h"
#include "NoGraphicsAPI/shader.slang"
#include "math.slang"

GPU_ROOT(MeshletCullPrepPassRoot, g_root);

[shader("compute")]
[numthreads(1, 1, 1)]
void cs_main() {
  g_root.primary_stats->draw_count.store(0);
  g_root.primary_stats->triangle_count.store(0);
  g_root.retest_stats->draw_count.store(0);
  g_root.retest_stats->triangle_count.store(0);
  g_root.deferred_count->store(0);

  const uint range_count = g_root.primary_dispatch->group_count_x.load();
  *g_root.primary_range_count = range_count;
  const uint2 groups = dispatch_grid(range_count, MESHLET_GRID_WIDTH);
  g_root.primary_dispatch->group_count_x.store(groups.x);
  g_root.primary_dispatch->group_count_y = groups.y;
  g_root.primary_dispatch->group_count_z = 1;
}
