#pragma once

#include "meshlet_cull_shared.h"

struct MeshletCullPrepPassRoot {
  MeshDispatchParams* meshlet_draw_dispatch_params;
  uint32 paddington[2];
};
