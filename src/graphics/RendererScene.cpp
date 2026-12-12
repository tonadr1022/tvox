#include "ModelLoad.hpp"
#include "Renderer.hpp"
#include "core/Assert.hpp"
#include "forward_pass_shared.h"
#include "meshlet_pass_shared.h"
#include <algorithm>
#include <array>
#include <bit>
#include <glm/geometric.hpp>
namespace gfx {
namespace {
float4x4 shader_matrix(const glm::mat4& matrix) {
  return std::bit_cast<float4x4>(glm::transpose(matrix));
}

std::array<glm::vec4, 6> make_frustum_planes(const glm::mat4& view_projection) {
  const auto row = [&view_projection](size_t row_idx) {
    return glm::vec4{view_projection[0][row_idx], view_projection[1][row_idx],
                     view_projection[2][row_idx], view_projection[3][row_idx]};
  };
  const glm::vec4 row0 = row(0);
  const glm::vec4 row1 = row(1);
  const glm::vec4 row2 = row(2);
  const glm::vec4 row3 = row(3);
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

void Renderer::upload_scene(gpu::UploadQueue& uploads, const Model& model) {
  auto& draws = resident_.draws;
  draws.reserve(model.draws.size());
  std::vector<InstanceGPUData> instance_data;
  std::vector<MeshGPUData> mesh_data;
  std::vector<MaterialGPUData> material_data;
  std::vector<MeshletCandidate> work;
  for (const auto& material : model.materials) {
    material_data.push_back({SampledTextures::first_material + material.albedo_idx});
  }
  for (const auto& mesh : model.meshes) {
    mesh_data.push_back({mesh.material_idx, mesh.meshlet_base, mesh.meshlet_count});
  }
  for (const auto& item : model.draws) {
    const auto& mesh = model.meshes.at(item.mesh_idx);
    FATAL_IF(draws.size() >= UINT32_MAX || work.size() > UINT32_MAX - mesh.meshlet_count,
             "Scene exceeds 32-bit draw limits");
    const auto id = static_cast<uint32>(draws.size());
    instance_data.push_back({.transform = shader_matrix(item.transform), .mesh_id = item.mesh_idx});
    draws.push_back({mesh.index_offset_idx, mesh.index_count});
    for (uint32 i = 0; i < mesh.meshlet_count; ++i) {
      work.push_back({id, mesh.meshlet_base + i});
    }
  }

  // All static geometry has one lifetime. Reserve one aligned range per stream.
  const auto bytes = []<typename T>(const std::vector<T>& stream) {
    return (stream.size() * sizeof(T) + 15) & ~size_t{15};
  };
  resident_.geometry = gpu::create_gpu_heap(
      device_,
      bytes(model.vertices) + bytes(model.indices) + bytes(instance_data) + bytes(mesh_data) +
          bytes(material_data) + bytes(model.meshlets) + bytes(model.meshlet_vertices) +
          bytes(model.meshlet_triangles) + bytes(work),
      gpu::MemoryType::gpu_only);
  FATAL_IF(!resident_.geometry.owner, "Scene heap allocation failed");
  gpu::BumpAllocator storage(resident_.geometry.range);
  const auto upload = [&]<typename T>(const std::vector<T>& stream) {
    const auto allocation = storage.allocate<T>(stream.size());
    FATAL_IF(!allocation.gpu, "Scene stream allocation failed");
    uploads.upload_buffer(gpu::gpu_range(allocation), {stream.data(), stream.size() * sizeof(T)});
    return allocation;
  };
  resident_.indices = gpu::gpu_range(upload(model.indices));
  resident_.scene = {
      .vertices = upload(model.vertices).gpu,
      .instances = upload(instance_data).gpu,
      .meshes = upload(mesh_data).gpu,
      .materials = upload(material_data).gpu,
      .meshlets = upload(model.meshlets).gpu,
      .meshlet_vertices = upload(model.meshlet_vertices).gpu,
      .meshlet_triangles = upload(model.meshlet_triangles).gpu,
      .candidates = upload(work).gpu,
      .candidate_count = static_cast<uint32>(work.size()),
  };
}

void Renderer::draw_scene(gpu::CommandBuffer* commands, gpu::BumpAllocator& scratch,
                          const glm::mat4& view_projection) const {
  const Scene& scene = resident_.scene;
  const auto& draws = resident_.draws;
  const auto transform = shader_matrix(view_projection);
  if (use_mesh_) {
    const auto root = scratch.allocate_root<MeshletPassRoot>();
    FATAL_IF(!root.cpu, "No room for mesh root");
    *root.cpu = {.view_proj = transform,
                 .vertices = scene.vertices,
                 .instances = scene.instances,
                 .meshes = scene.meshes,
                 .materials = scene.materials,
                 .meshlets = scene.meshlets,
                 .meshlet_vertices = scene.meshlet_vertices,
                 .meshlet_triangles = scene.meshlet_triangles,
                 .candidates = scene.candidates,
                 .candidate_count = scene.candidate_count};
    std::ranges::transform(make_frustum_planes(view_projection), root.cpu->frustum_planes,
                           [](glm::vec4 plane) { return std::bit_cast<float4>(plane); });
    gpu::draw_meshlets(commands, root.gpu,
                       {1 + (scene.candidate_count - 1) / MESHLET_TASK_GROUP_SIZE, 1, 1});
  } else {
    for (uint32 id = 0; id < draws.size(); ++id) {
      const auto root = scratch.allocate_root<ForwardRoot>();
      FATAL_IF(!root.cpu, "No room for indexed root");
      *root.cpu = {.view_proj = transform,
                   .vertices = scene.vertices,
                   .instance_data = scene.instances,
                   .mesh_data = scene.meshes,
                   .material_data = scene.materials,
                   .instance_id = id};
      gpu::draw_indexed(commands, root.gpu, resident_.indices, gpu::IndexType::uint32,
                        draws[id].index_count, 1, draws[id].first_index);
    }
  }
}
} // namespace gfx
