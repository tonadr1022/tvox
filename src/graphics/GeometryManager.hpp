#pragma once

#include "NoGraphicsAPI/NoGraphicsAPI.hpp"
#include "graphics/BufferAllocator.hpp"
#include "instance_data_shared.h"
#include "meshlet_pass_shared.h"
#include "meshlet_shared.h"
#include "vertex_shared.h"
#include <span>

namespace gfx {

struct ModelGeometryAllocation {
  Allocation<Vertex> vertices;
  Allocation<uint32> indices;
  Allocation<MeshGPUData> meshes;
  Allocation<uint32> meshlet_vertices;
  Allocation<MeshletTriangle> meshlet_triangles;
  Allocation<MeshletGPUData> meshlets;
  Allocation<InstanceGPUData> instance_datas;
};

class GeometryManager {
public:
  explicit GeometryManager(gpu::Device* device);

  ModelGeometryAllocation
  allocate(std::span<const Vertex> vertices, std::span<const uint32> indices,
           std::span<const MeshGPUData> meshes, std::span<const MeshletTriangle> meshlet_triangles,
           std::span<const uint32> meshlet_vertices, std::span<const MeshletGPUData> meshlet_datas,
           std::span<const InstanceGPUData> instance_datas);
  void free(ModelGeometryAllocation& allocation);

private:
  gpu::Device* device_{};
  BufferAllocator vertex_allocator_{device_};
  BufferAllocator index_allocator_{device_};
  BufferAllocator mesh_data_allocator_{device_};
  BufferAllocator meshlet_triangle_allocator_{device_};
  BufferAllocator meshlet_vertex_allocator_{device_};
  BufferAllocator meshlet_data_allocator_{device_};
  BufferAllocator instance_data_allocator_{device_};

  static constexpr size_t k_heap_size_bytes = 1024ull * 1024 * 128; // 128 MB
  static constexpr size_t k_max_allocations_per_heap = 1024ull * 100;
};

} // namespace gfx
