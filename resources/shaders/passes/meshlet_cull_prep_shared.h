#pragma once

#include "meshlet_cull_shared.h"

struct MeshletCullPrepPassRoot {
  MeshDispatchParams* output_dispatch;
  uint32 paddington[2];
};
