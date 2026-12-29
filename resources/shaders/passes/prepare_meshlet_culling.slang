#include "meshlet_cull_args_shared.h"
#include "NoGraphicsAPI/shader.slang"
#include "math.slang"

GPU_ROOT(PrepareMeshletCullingRoot, g_root);

[shader("compute")]
[numthreads(1, 1, 1)]
void cs_prepare_meshlet_culling() {
  g_root.primary_counts->meshlet_count.store(0);
  g_root.primary_counts->triangle_count.store(0);
  g_root.retest_counts->meshlet_count.store(0);
  g_root.retest_counts->triangle_count.store(0);
  g_root.deferred_count->store(0);

  const uint range_count = g_root.primary_cull_dispatch_args->group_count_x.load();
  *g_root.primary_range_count = range_count;
  const uint2 groups = dispatch_grid(range_count, MESHLET_DISPATCH_GRID_WIDTH);
  g_root.primary_cull_dispatch_args->group_count_x.store(groups.x);
  g_root.primary_cull_dispatch_args->group_count_y = groups.y;
  g_root.primary_cull_dispatch_args->group_count_z = 1;
}
