#include "meshlet_cull_args_shared.h"
#include "batched_meshlet_draw_args.slang"
#include "NoGraphicsAPI/shader.slang"

GPU_ROOT(BuildRetestDrawArgsRoot, g_root);

[shader("compute")]
[numthreads(1, 1, 1)]
void cs_build_retest_draw_args() {
  const uint visible_meshlet_count = g_root.counts->meshlet_count.load();
  write_batched_meshlet_draw_args(g_root.draw_args, g_root.draw_batch_count, visible_meshlet_count);
}
