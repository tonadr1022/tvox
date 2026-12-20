#include "meshlet_cull_prep_shared.h"
#include "NoGraphicsAPI/shader.slang"

GPU_ROOT(MeshletCullPrepPassRoot, g_root)

[shader("compute")]
[numthreads(32, 1, 1)]
void cs_main(uint thread_idx: SV_GroupThreadID) {
  if (thread_idx == 0) {
    g_root.group_count->store(0);
  }
}
