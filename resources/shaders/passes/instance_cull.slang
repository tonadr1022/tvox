#include "instance_cull_shared.h"

[shader("compute")]
[numthreads(64, 1, 1)]
void cs_main(uint dispatch_thread_idx: SV_DispatchThreadID) {
  // read instance datas
  // output
}
