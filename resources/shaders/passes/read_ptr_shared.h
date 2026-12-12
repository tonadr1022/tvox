#pragma once

#ifdef __SLANG__
#define TVOX_READ_PTR(T) Ptr<T, Access.Read>
#else
#define TVOX_READ_PTR(T) const T*
#endif
