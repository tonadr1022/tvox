#include "meshlet_cull_prep_shared.h"
#include "meshlet_draw_args.slang"
#include "NoGraphicsAPI/shader.slang"

GPU_ROOT(MeshletCullRetestFinalizePassRoot, g_root);

[shader("compute")]
[numthreads(1, 1, 1)]
void cs_finalize_retest() {
  const uint visible_count = g_root.stats->draw_count.load();
  write_meshlet_draw_args(g_root.draw_args, g_root.draw_batch_count, visible_count);
}
