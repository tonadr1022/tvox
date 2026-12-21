#include "instance_cull_prep_shared.h"
#include "NoGraphicsAPI/shader.slang"

GPU_ROOT(InstanceCullPrepPassRoot, g_root)

[shader("compute")]
[numthreads(1, 1, 1)]
void cs_main() {
  g_root.output->count.store(0);
}
