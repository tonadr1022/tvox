#pragma once

#include <NoGraphicsAPIUtility/shader_types.h>

struct ImGuiGPUVertex {
  float2 position;
  float2 uv;
  uint32 color;
};

struct ImGuiRoot {
  ImGuiGPUVertex* vertices;
  float2 display_pos;
  float2 framebuffer_scale;
  float2 framebuffer_size;
  uint32 texture_idx;
  uint32 padding[3];
};

#ifndef __SLANG__
static_assert(sizeof(ImGuiGPUVertex) == 20);
static_assert(sizeof(ImGuiRoot) == 48);
#endif
