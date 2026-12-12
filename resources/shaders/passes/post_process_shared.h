#pragma once

#include <NoGraphicsAPIUtility/shader_types.h> // IWYU pragma: keep

struct PostProcessRoot {
  float mult;
  uint32 tex;
  float padding1;
  float padding2;
};

#ifndef __SLANG__
static_assert(sizeof(PostProcessRoot) == 16);
#endif
