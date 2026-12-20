#include "GeometryManager.hpp"
#include "core/Assert.hpp"
#include "meshlet_shared.h"

namespace gfx {

GeometryManager::GeometryManager(gpu::Device* device) : device_(device) {
  FATAL_IF(!device_, "Invalid device");
}

ModelGeometryAllocation GeometryManager::allocate(
    std::span<const Vertex> vertices, std::span<const uint32> indices,
    std::span<const Mesh2GPUData> meshes, std::span<const MeshletTriangle> meshlet_triangles,
    std::span<const uint32> meshlet_vertices, std::span<const MeshletGPUData> meshlet_datas,
    std::span<const InstanceGPUData> instance_datas) {
  return ModelGeometryAllocation{
      .vertices = vertex_allocator_.allocate(vertices),
      .indices = index_allocator_.allocate(indices),
      .meshes = mesh_data_allocator_.allocate(meshes),
      .meshlet_vertices = meshlet_vertex_allocator_.allocate(meshlet_vertices),
      .meshlet_triangles = meshlet_triangle_allocator_.allocate(meshlet_triangles),
      .meshlets = meshlet_data_allocator_.allocate(meshlet_datas),
      .instance_datas = instance_data_allocator_.allocate(instance_datas),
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
}

} // namespace gfx
