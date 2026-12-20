#pragma once

#include <NoGraphicsAPIUtility/shader_types.h>

#ifdef __SLANG__
typealias ReadPtr<T> = Ptr<T, Access.Read>;

struct PageRef {
  uint32 page_idx;
  uint32 element_offset;
};

#else
template <typename T>
using ReadPtr = const T*;

struct PageRef {
  uint32 page_idx;
  uint32 element_offset;
};

template <typename T>
using Atomic = T;

#endif
