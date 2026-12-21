#include "meshlet_cull_prep_shared.h"
#include "NoGraphicsAPI/shader.slang"

GPU_ROOT(MeshletCullPrepPassRoot, g_root)

[shader("compute")]
[numthreads(1, 1, 1)]
void cs_main() {
  g_root.meshlet_draw_dispatch_params->group_count_x.store(0);
  g_root.meshlet_draw_dispatch_params->group_count_y = 1;
  g_root.meshlet_draw_dispatch_params->group_count_z = 1;
}
