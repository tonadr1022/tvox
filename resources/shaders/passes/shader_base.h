#pragma once

#include <NoGraphicsAPIUtility/shader_types.h>

#ifdef __SLANG__
typealias ReadPtr<T> = Ptr<T, Access.Read>;

struct PageRef {
  uint32 page_idx;
  uint32 element_offset;
};

#define SAMPLER_NEAREST_REPEAT_ID 0
#define SAMPLER_NEAREST_CLAMP 1
#define SAMPLER_LINEAR_CLAMP 2
#define SAMPLER_LINEAR_REPEAT 3

#else
template <typename T>
using ReadPtr = const T*;

template <typename T>
using Atomic = T;

#endif
