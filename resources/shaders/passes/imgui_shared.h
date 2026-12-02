#pragma once

#include "shader_defines.h"

struct ImGuiGPUVertex {
  float2 position;
  float2 uv;
  uint32_t color;
};

struct ImGuiRoot {
  ImGuiGPUVertex* vertices;
  float2 display_pos;
  float2 framebuffer_scale;
  float2 framebuffer_size;
  uint32_t texture_idx;
  uint32_t padding[3];
};

#ifndef __SLANG__
static_assert(sizeof(ImGuiGPUVertex) == 20);
static_assert(sizeof(ImGuiRoot) == 48);
#endif
