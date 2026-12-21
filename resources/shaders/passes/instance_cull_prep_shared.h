#pragma once

#include "NoGraphicsAPIUtility/shader_types.h"
#include "read_ptr_shared.h"

struct VisibleCount {
  Atomic<uint32> count;
  uint3 paddington[3];
};

struct InstanceCullPrepPassRoot {
  VisibleCount* output;
  uint32 paddington[2];
};
