#pragma once

#include "NoGraphicsAPI/NoGraphicsAPI.hpp"
#include "NoGraphicsAPIUtility/heap_allocator.hpp"
#include "NoGraphicsAPIUtility/upload_queue.hpp"
#include "core/Assert.hpp"
#include "instance_data_shared.h"
#include "meshlet_shared.h"
#include "vertex_shared.h"
#include <span>
#include <vector>

namespace gfx {

template <typename T>
struct Allocation : public gpu::HeapAllocation<T> {

  Allocation() = default;

  Allocation(gpu::HeapAllocation<T> allocation, uint32_t heap_idx)
      : gpu::HeapAllocation<T>(allocation), heap_index(heap_idx) {
  }

  uint32 heap_index{};
};

struct ModelGeometryAllocation {
  Allocation<Vertex> vertices;
  Allocation<uint32> indices;
  Allocation<MeshGPUData> meshes;
  Allocation<uint32> meshlet_vertices;
  Allocation<MeshletTriangle> meshlet_triangles;
  Allocation<MeshletGPUData> meshlets;
  Allocation<InstanceGPUData> instance_datas;
};

struct MultiHeapAllocator {
  explicit MultiHeapAllocator(gpu::Device* device) : device_(device) {
    FATAL_IF(!device_, "Invalid device");
  }

  template <typename T>
  Allocation<T> allocate(gpu::UploadQueue& uploads, std::span<const T> data) {
    FATAL_IF(data.size_bytes() > k_heap_size_bytes, "Allocation size exceeds heap size");
    Allocation<T> result{};

    for (size_t i = 0; i < heaps_.size(); ++i) {
      auto& heap = heaps_[i];
      auto allocation = heap.allocator.allocate<T>(data.size());
      if (allocation.range.size > 0) {
        result = {allocation, static_cast<uint32_t>(i)};
        result.heap_index = i;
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

    uploads.upload_buffer(gpu::gpu_range(result.range),
                          gpu::ByteSpan{data.data(), data.size_bytes()});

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

class GeometryManager {
public:
  explicit GeometryManager(gpu::Device* device);

  ModelGeometryAllocation allocate(gpu::UploadQueue& uploads, std::span<const Vertex> vertices,
                                   std::span<const uint32> indices,
                                   std::span<const MeshGPUData> meshes,
                                   std::span<const MeshletTriangle> meshlet_triangles,
                                   std::span<const uint32> meshlet_vertices,
                                   std::span<const MeshletGPUData> meshlet_datas,
                                   std::span<const InstanceGPUData> instance_datas);
  void free(ModelGeometryAllocation& allocation);

  template <typename T>
  Allocation<T> allocate(gpu::UploadQueue& uploads, std::span<const T> data);

  template <typename T>
  void free(Allocation<T>& allocation);

private:
  gpu::Device* device_{};
  MultiHeapAllocator vertex_allocator_{device_};
  MultiHeapAllocator index_allocator_{device_};
  MultiHeapAllocator mesh_data_allocator_{device_};
  MultiHeapAllocator meshlet_triangle_allocator_{device_};
  MultiHeapAllocator meshlet_vertex_allocator_{device_};
  MultiHeapAllocator meshlet_data_allocator_{device_};
  MultiHeapAllocator instance_data_allocator_{device_};

  // struct Heap {
  //   gpu::GpuHeap heap{};
  //   gpu::HeapAllocator allocator;
  // };
  // std::vector<Heap> heaps_;

  static constexpr size_t k_heap_size_bytes = 1024ull * 1024 * 128;
  static constexpr size_t k_max_allocations_per_heap = 1024ull * 100;
};

} // namespace gfx
