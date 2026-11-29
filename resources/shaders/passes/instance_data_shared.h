#pragma once

#include "shader_defines.h"

struct InstanceGPUData {
  float3 position;
  float scale;
};

#if !defined(__SLANG__)
static_assert(offsetof(InstanceGPUData, position) == 0);
static_assert(offsetof(InstanceGPUData, scale) == 12);
static_assert(sizeof(InstanceGPUData) == 16);
#endif
