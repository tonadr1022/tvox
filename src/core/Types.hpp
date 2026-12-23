#pragma once

#include <expected>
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

template <typename T>
using ref_ptr = std::shared_ptr<T>;

template <typename T, typename... Args>
  requires(!std::is_array_v<T>)
constexpr ref_ptr<T> make_ref(Args&&... args) {
  return std::make_unique<T>(std::forward<Args>(args)...);
}

template <typename T>
  requires(std::is_unbounded_array_v<T>)
constexpr ref_ptr<T> make_ref(std::size_t size) {
  return std::make_unique<T>(size);
}

template <typename T, typename... Args>
  requires(std::is_bounded_array_v<T>)
void make_ref(Args&&...) = delete;

struct Failure {};

template <typename T>
using Result = std::expected<T, Failure>;

template <typename T>
using FailureResult = std::unexpected<Failure>;

class NonCopyable {
public:
  NonCopyable() = default;
  NonCopyable(const NonCopyable&) = delete;
  NonCopyable& operator=(const NonCopyable&) = delete;
  NonCopyable(NonCopyable&&) = default;
  NonCopyable& operator=(NonCopyable&&) = default;
};
