#include "ModelLoad.hpp"
#include "NoGraphicsAPI/NoGraphicsAPI.hpp"
#include "NoGraphicsAPI/types.h"
#include "NoGraphicsAPIUtility/bump_allocator.hpp"
#include "NoGraphicsAPIUtility/shader_types.h"
#include "NoGraphicsAPIUtility/upload_queue.hpp"
#include "Renderer.hpp"
#include "core/Assert.hpp"
#include "forward_pass_shared.h"
#include "glm/ext/matrix_float4x4.hpp"
#include "glm/ext/vector_float4.hpp"
#include "glm/matrix.hpp"
#include "instance_data_shared.h"
#include "meshlet_pass_shared.h"
#include "meshlet_shared.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <glm/geometric.hpp>
#include <vector>
namespace gfx {
namespace {
float4x4 to_shader_matrix(const glm::mat4& matrix) {
  return std::bit_cast<float4x4>(glm::transpose(matrix));
}

std::array<glm::vec4, 6> make_frustum_planes(const glm::mat4& view_projection) {
  const auto get_row = [&view_projection](size_t row_idx) {
    return glm::vec4{view_projection[0][row_idx], view_projection[1][row_idx],
                     view_projection[2][row_idx], view_projection[3][row_idx]};
  };
  const glm::vec4 row0 = get_row(0);
  const glm::vec4 row1 = get_row(1);
  const glm::vec4 row2 = get_row(2);
  const glm::vec4 row3 = get_row(3);
  std::array<glm::vec4, 6> planes{
      row3 + row0, row3 - row0, row3 + row1, row3 - row1, row2, row3 - row2,
  };
  for (glm::vec4& plane : planes) {
    const float normal_length = glm::length(glm::vec3{plane});
    FATAL_IF(normal_length <= 0.0f, "Invalid camera frustum plane");
    plane /= normal_length;
  }
  return planes;
}

} // namespace

void Renderer::upload_static_model(gpu::UploadQueue& uploads, const ImportedModel& model) {
  auto& draws = resident_model_.draws;
  draws.reserve(model.mesh_draws.size());
  std::vector<InstanceGPUData> instance_data;
  std::vector<MeshGPUData> mesh_data;
  std::vector<MaterialGPUData> material_data;
  std::vector<MeshletCandidate> work;
  material_data.reserve(model.materials.size());
  for (const auto& material : model.materials) {
    material_data.push_back(
        {resident_model_.images.at(material.albedo_idx).sampled_index().value()});
  }
  mesh_data.reserve(model.meshes.size());
  for (const auto& mesh : model.meshes) {
    mesh_data.push_back({mesh.material_idx, mesh.meshlet_base, mesh.meshlet_count});
  }
  for (const auto& item : model.mesh_draws) {
    const auto& mesh = model.meshes.at(item.mesh_idx);
    FATAL_IF(draws.size() >= UINT32_MAX || work.size() > UINT32_MAX - mesh.meshlet_count,
             "Static model exceeds 32-bit draw limits");
    const auto id = static_cast<uint32>(draws.size());
    instance_data.push_back(
        {.transform = to_shader_matrix(item.transform), .mesh_id = item.mesh_idx});
    draws.push_back({mesh.index_offset_idx, mesh.index_count});
    for (uint32 i = 0; i < mesh.meshlet_count; ++i) {
      work.push_back({id, mesh.meshlet_base + i});
    }
  }

  // All static geometry has one lifetime. Reserve one aligned range per stream.
  const auto aligned_bytes = []<typename T>(const std::vector<T>& stream) {
    return (stream.size() * sizeof(T) + 15) & ~size_t{15};
  };
  resident_model_.geometry = gpu::create_gpu_heap(
      device_,
      aligned_bytes(model.vertices) + aligned_bytes(model.indices) + aligned_bytes(instance_data) +
          aligned_bytes(mesh_data) + aligned_bytes(material_data) + aligned_bytes(model.meshlets) +
          aligned_bytes(model.meshlet_vertices) + aligned_bytes(model.meshlet_triangles) +
          aligned_bytes(work),
      gpu::MemoryType::gpu_only);
  FATAL_IF(!resident_model_.geometry.owner, "Static model heap allocation failed");
  gpu::BumpAllocator storage(resident_model_.geometry.range);
  const auto upload_stream = [&]<typename T>(const std::vector<T>& stream) {
    const auto allocation = storage.allocate<T>(stream.size());
    FATAL_IF(!allocation.gpu, "Static model stream allocation failed");
    uploads.upload_buffer(gpu::gpu_range(allocation), {stream.data(), stream.size() * sizeof(T)});
    return allocation;
  };
  resident_model_.indices = gpu::gpu_range(upload_stream(model.indices));
  resident_model_.data = {
      .vertices = upload_stream(model.vertices).gpu,
      .instances = upload_stream(instance_data).gpu,
      .meshes = upload_stream(mesh_data).gpu,
      .materials = upload_stream(material_data).gpu,
      .meshlets = upload_stream(model.meshlets).gpu,
      .meshlet_vertices = upload_stream(model.meshlet_vertices).gpu,
      .meshlet_triangles = upload_stream(model.meshlet_triangles).gpu,
      .candidates = upload_stream(work).gpu,
      .candidate_count = static_cast<uint32>(work.size()),
  };
}

void Renderer::draw_static_model(gpu::CommandBuffer* commands, gpu::BumpAllocator& scratch,
                                 const glm::mat4& view_projection) const {
  const StaticModel& data = resident_model_.data;
  const auto& draws = resident_model_.draws;
  const auto transform = to_shader_matrix(view_projection);
  if (use_mesh_shaders_) {
    const auto root = scratch.allocate_root<MeshletPassRoot>();
    FATAL_IF(!root.cpu, "No room for mesh root");
    *root.cpu = {.view_proj = transform,
                 .vertices = data.vertices,
                 .instances = data.instances,
                 .meshes = data.meshes,
                 .materials = data.materials,
                 .meshlets = data.meshlets,
                 .meshlet_vertices = data.meshlet_vertices,
                 .meshlet_triangles = data.meshlet_triangles,
                 .candidates = data.candidates,
                 .candidate_count = data.candidate_count};
    std::ranges::transform(make_frustum_planes(view_projection), root.cpu->frustum_planes,
                           [](glm::vec4 plane) { return std::bit_cast<float4>(plane); });
    gpu::draw_meshlets(commands, root.gpu,
                       {1 + (data.candidate_count - 1) / MESHLET_TASK_GROUP_SIZE, 1, 1});
  } else {
    for (uint32 id = 0; id < draws.size(); ++id) {
      const auto root = scratch.allocate_root<ForwardRoot>();
      FATAL_IF(!root.cpu, "No room for indexed root");
      *root.cpu = {.view_proj = transform,
                   .vertices = data.vertices,
                   .instance_data = data.instances,
                   .mesh_data = data.meshes,
                   .material_data = data.materials,
                   .instance_id = id};
      gpu::draw_indexed(commands, root.gpu, resident_model_.indices, gpu::IndexType::uint32,
                        draws[id].index_count, 1, draws[id].first_index);
    }
  }
}
} // namespace gfx
