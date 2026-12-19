#include "GeometryManager.hpp"
#include "NoGraphicsAPIUtility/upload_queue.hpp"
#include "core/Assert.hpp"
#include "meshlet_shared.h"

namespace gfx {

GeometryManager::GeometryManager(gpu::Device* device) : device_(device) {
  FATAL_IF(!device_, "Invalid device");
}

ModelGeometryAllocation GeometryManager::allocate(
    gpu::UploadQueue& uploads, std::span<const Vertex> vertices, std::span<const uint32> indices,
    std::span<const MeshGPUData> meshes, std::span<const MeshletTriangle> meshlet_triangles,
    std::span<const uint32> meshlet_vertices, std::span<const MeshletGPUData> meshlet_datas,
    std::span<const InstanceGPUData> instance_datas) {
  return ModelGeometryAllocation{
      .vertices = vertex_allocator_.allocate(uploads, vertices),
      .indices = index_allocator_.allocate(uploads, indices),
      .meshes = mesh_data_allocator_.allocate(uploads, meshes),
      .meshlet_vertices = meshlet_vertex_allocator_.allocate(uploads, meshlet_vertices),
      .meshlet_triangles = meshlet_triangle_allocator_.allocate(uploads, meshlet_triangles),
      .meshlets = meshlet_data_allocator_.allocate(uploads, meshlet_datas),
      instance_data_allocator_.allocate(uploads, instance_datas),
  };
}

void GeometryManager::free(ModelGeometryAllocation& allocation) {
  vertex_allocator_.free(allocation.vertices);
  index_allocator_.free(allocation.indices);
  mesh_data_allocator_.free(allocation.meshes);
  meshlet_vertex_allocator_.free(allocation.meshlet_vertices);
  meshlet_triangle_allocator_.free(allocation.meshlet_triangles);
  meshlet_data_allocator_.free(allocation.meshlets);
  instance_data_allocator_.free(allocation.instance_datas);
  // free(allocation.vertices);
  // free(allocation.indices);
  // free(allocation.meshes);
  // free(allocation.instance_datas);
}

// template <typename T>
// void GeometryManager::free(Allocation<T>& allocation) {
// FATAL_IF(!allocation.range.gpu, "Attempting to free unallocated allocation");
// FATAL_IF(allocation.heap_index >= heaps_.size(), "Invalid heap index for allocation");
// heaps_.at(allocation.heap_index).allocator.free(allocation);
// allocation = {};
// }

// template <typename T>
// Allocation<T> GeometryManager::allocate(gpu::UploadQueue& uploads, std::span<const T> data) {
// FATAL_IF(data.size_bytes() > k_heap_size_bytes, "Allocation size exceeds heap size");
// Allocation<T> result{};
//
// for (size_t i = 0; i < heaps_.size(); ++i) {
//   auto& heap = heaps_[i];
//   auto allocation = heap.allocator.allocate<T>(data.size());
//   if (allocation.range.size > 0) {
//     result = {allocation, static_cast<uint32_t>(i)};
//     result.heap_index = i;
//   }
// }
//
// if (!result.range.gpu) {
//   gpu::GpuHeap heap = gpu::create_gpu_heap(device_, k_heap_size_bytes,
//   gpu::MemoryType::gpu_only); FATAL_IF(!heap.range.gpu, "Failed to create new heap");
//   heaps_.emplace_back(heap, gpu::HeapAllocator(heap.range, k_max_allocations_per_heap));
//   auto allocation = heaps_.back().allocator.allocate<T>(data.size());
//   FATAL_IF(!allocation.range.gpu, "Failed to allocate from new heap");
//   result = {allocation, static_cast<uint32_t>(heaps_.size() - 1)};
// }
//
// uploads.upload_buffer(gpu::gpu_range(result.range),
//                       gpu::ByteSpan{data.data(), data.size_bytes()});
//
// return result;
// }

} // namespace gfx
