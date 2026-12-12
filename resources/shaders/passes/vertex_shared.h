#pragma once

#include <NoGraphicsAPIUtility/shader_types.h>

struct Vertex {
  float3 position;
  float2 uv;
};

#ifndef __SLANG__
static_assert(sizeof(Vertex) == 20);
#endif
