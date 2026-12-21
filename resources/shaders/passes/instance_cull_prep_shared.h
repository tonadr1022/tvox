#pragma once

#include "NoGraphicsAPIUtility/shader_types.h"

struct VisibleCount {
  uint32 count;
  uint3 pad[3];
};

struct InstanceCullPrepPassRoot {
  VisibleCount* output;
  uint32 paddington[2];
};
