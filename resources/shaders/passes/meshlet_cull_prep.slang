#include "meshlet_cull_prep_shared.h"
#include "NoGraphicsAPI/shader.slang"

GPU_ROOT(MeshletCullPrepPassRoot, g_root)

[shader("compute")]
[numthreads(1, 1, 1)]
void cs_main() {
  g_root.output_dispatch->group_count_x.store(0);
  g_root.output_dispatch->group_count_y = 1;
  g_root.output_dispatch->group_count_z = 1;
  g_root.meshlet_cull_dispatch.group_count_x.store(g_root.instance_cull_visible_count_output.count +
                                                   MESHLET2_TASK_GROUP_SIZE -
                                                   1 / MESHLET2_TASK_GROUP_SIZE);
  g_root.meshlet_cull_dispatch.group_count_y = 1;
  g_root.meshlet_cull_dispatch.group_count_z = 1;
}
