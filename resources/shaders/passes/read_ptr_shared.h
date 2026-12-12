#pragma once

#ifdef __SLANG__
typealias ReadPtr<T> = Ptr<T, Access.Read>;
#else
template <typename T>
using ReadPtr = const T*;
#endif
