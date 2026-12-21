#pragma once

#include "NoGraphicsAPI/NoGraphicsAPI.hpp"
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
  Allocation<T> allocate(size_t element_count) {
    size_t size_bytes = element_count * sizeof(T);
    FATAL_IF(size_bytes > k_heap_size_bytes, "Allocation size exceeds heap size");
    Allocation<T> result{};

    for (size_t i = 0; i < heaps_.size(); ++i) {
      auto& heap = heaps_[i];
      auto allocation = heap.allocator.allocate<T>(element_count);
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
      heaps_.emplace_back(heap, init_heap_allocator(heap));
      auto allocation = heaps_.back().allocator.allocate<T>(element_count);
      FATAL_IF(!allocation.range.gpu, "Failed to allocate from new heap");
      result = {allocation, static_cast<uint32_t>(heaps_.size() - 1)};
    }

    return result;
  }

  template <typename T>
  Allocation<T> allocate(std::span<const T> data) {
    return allocate<T>(data.size());
  }

  template <typename T>
  void free(Allocation<T>& allocation) {
    FATAL_IF(!allocation.range.gpu, "Attempting to free unallocated allocation");
    FATAL_IF(allocation.heap_index >= heaps_.size(), "Invalid heap index for allocation");
    heaps_.at(allocation.heap_index).allocator.free(allocation);
    allocation = {};
  }

  void clear() {
    for (auto& heap : heaps_) {
      heap.allocator = init_heap_allocator(heap.heap);
    }
  }

  struct Heap {
    gpu::GpuHeap heap{};
    gpu::HeapAllocator allocator;
  };

  gpu::Device* device_{};
  std::vector<Heap> heaps_;

  static constexpr size_t k_heap_size_bytes = 1024ull * 1024 * 128;
  static constexpr size_t k_max_allocations_per_heap = 1024ull * 100;

private:
  gpu::HeapAllocator init_heap_allocator(const gpu::GpuHeap& heap) {
    return {heap.range, k_max_allocations_per_heap};
  }
};

// class TransientBufferAllocator {
//   explicit TransientBufferAllocator(gpu::Device* device) : device_(device) {
//     FATAL_IF(!device_, "Invalid device");
//   }
//
//   struct Allocation {
//     uint32_t heap_index{};
//   };
//
//   template <typename T>
//   gpu::GpuCpuRange<T> allocate(size_t element_count, gpu::MemoryType memory_type) {
//     gpu::GpuCpuRange<T> result{};
//     FATAL_IF(memory_type != gpu::MemoryType::gpu_only);
//     // iterate thru all the heaps and find one with space
//
//     return result;
//   }
//
// private:
//   gpu::Device* device_{};
//   struct Heap {
//     gpu::GpuHeap heap{};
//     gpu::BumpAllocator allocator;
//   };
// };

} // namespace gfx
