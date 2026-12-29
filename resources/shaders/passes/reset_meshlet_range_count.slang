#include "reset_meshlet_range_count_shared.h"
#include "NoGraphicsAPI/shader.slang"

GPU_ROOT(ResetMeshletRangeCountRoot, g_root)

[shader("compute")]
[numthreads(1, 1, 1)]
void cs_reset_meshlet_range_count() {
  g_root.primary_cull_dispatch_args->group_count_x.store(0);
  g_root.primary_cull_dispatch_args->group_count_y = 1;
  g_root.primary_cull_dispatch_args->group_count_z = 1;
}
