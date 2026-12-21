#pragma once

#include "shader_base.h" // IWYU pragma: keep

struct PostProcessRoot {
  float mult;
  uint32 tex;
  float padding[2];
};
