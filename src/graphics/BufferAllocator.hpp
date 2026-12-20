#pragma once

#include "NoGraphicsAPIUtility/heap_allocator.hpp"
#include "core/Assert.hpp"
#include <span>
namespace gfx {

template <typename T>
struct Allocation : public gpu::HeapAllocation<T> {

  Allocation() = default;

  Allocation(gpu::HeapAllocation<T> allocation, uint32 heap_idx)
      : gpu::HeapAllocation<T>(allocation), heap_index(heap_idx) {
  }

  uint32 heap_index{};
};

struct MultiHeapAllocator {
  explicit MultiHeapAllocator(gpu::Device* device) : device_(device) {
    FATAL_IF(!device_, "Invalid device");
  }

  template <std::ranges::contiguous_range R>
    requires std::ranges::sized_range<R>
  Allocation<std::ranges::range_value_t<R>> allocate(R&& range) {
    using T = std::ranges::range_value_t<R>;
    return allocate(std::span<const T>(std::ranges::data(range), std::ranges::size(range)));
  }

  template <typename T>
  Allocation<T> allocate(std::span<const T> data) {
    FATAL_IF(data.size_bytes() > k_heap_size_bytes, "Allocation size exceeds heap size");
    Allocation<T> result{};

    for (size_t i = 0; i < heaps_.size(); ++i) {
      auto& heap = heaps_[i];
      auto allocation = heap.allocator.allocate<T>(data.size());
      if (allocation.range.size > 0) {
        result = {allocation, static_cast<uint32_t>(i)};
        result.heap_index = i;
        break;
      }
    }

    if (!result.range.gpu) {
      gpu::GpuHeap heap =
          gpu::create_gpu_heap(device_, k_heap_size_bytes, gpu::MemoryType::gpu_only);
      FATAL_IF(!heap.range.gpu, "Failed to create new heap");
      heaps_.emplace_back(heap, gpu::HeapAllocator(heap.range, k_max_allocations_per_heap));
      auto allocation = heaps_.back().allocator.allocate<T>(data.size());
      FATAL_IF(!allocation.range.gpu, "Failed to allocate from new heap");
      result = {allocation, static_cast<uint32_t>(heaps_.size() - 1)};
    }

    return result;
  }

  template <typename T>
  void free(Allocation<T>& allocation) {
    FATAL_IF(!allocation.range.gpu, "Attempting to free unallocated allocation");
    FATAL_IF(allocation.heap_index >= heaps_.size(), "Invalid heap index for allocation");
    heaps_.at(allocation.heap_index).allocator.free(allocation);
    allocation = {};
  }

  struct Heap {
    gpu::GpuHeap heap{};
    gpu::HeapAllocator allocator;
  };

  gpu::Device* device_{};
  std::vector<Heap> heaps_;

  static constexpr size_t k_heap_size_bytes = 1024ull * 1024 * 128;
  static constexpr size_t k_max_allocations_per_heap = 1024ull * 100;
};

} // namespace gfx
