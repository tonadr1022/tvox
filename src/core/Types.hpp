#pragma once

#include <memory>
#include <type_traits>
#include <utility>

template <typename T, typename Deleter = std::default_delete<T>>
using scoped_ptr = std::unique_ptr<T, Deleter>;

template <typename T, typename... Args>
  requires(!std::is_array_v<T>)
constexpr scoped_ptr<T> make_scoped(Args&&... args) {
  return std::make_unique<T>(std::forward<Args>(args)...);
}

template <typename T>
  requires(std::is_unbounded_array_v<T>)
constexpr scoped_ptr<T> make_scoped(std::size_t size) {
  return std::make_unique<T>(size);
}

template <typename T, typename... Args>
  requires(std::is_bounded_array_v<T>)
void make_scoped(Args&&...) = delete;
