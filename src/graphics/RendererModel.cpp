#include "ModelLoad.hpp"
#include "NoGraphicsAPI/NoGraphicsAPI.hpp"
#include "NoGraphicsAPI/types.h"
#include "NoGraphicsAPIUtility/bump_allocator.hpp"
#include "NoGraphicsAPIUtility/shader_types.h"
#include "NoGraphicsAPIUtility/upload_queue.hpp"
#include "Renderer.hpp"
#include "core/Assert.hpp"
#include "instance_data_shared.h"
#include "meshlet_pass_shared.h"
#include "meshlet_shared.h"
#include <NoGraphicsAPIUtility/math.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace gfx {
namespace {

std::array<float4, 6> make_frustum_planes(const float4x4& view_projection) {
  const float4& r0 = view_projection.rows[0];
  const float4& r1 = view_projection.rows[1];
  const float4& r2 = view_projection.rows[2];
  const float4& r3 = view_projection.rows[3];

  std::array<float4, 6> planes{
      r3 + r0, r3 - r0, r3 + r1, r3 - r1, r2, r3 - r2,
  };
  for (float4& plane : planes) {
    const float normal_length = math::length(float3{plane.x, plane.y, plane.z});
    FATAL_IF(normal_length <= 0.0f, "Invalid camera frustum plane");
    plane /= normal_length;
  }
  return planes;
}

} // namespace

Renderer::ResidentModel::~ResidentModel() {
  gpu::destroy_gpu_heap(geometry);
}

void Renderer::upload_static_model(gpu::UploadQueue& uploads, ResidentModel& resident,
                                   const ImportedModel& model, std::span<const float3> positions) {
  std::vector<InstanceGPUData> instance_data;
  std::vector<MeshGPUData> mesh_data;
  std::vector<MaterialGPUData> material_data;
  std::vector<MeshletCandidate> work;
  material_data.reserve(model.materials.size());
  for (const auto& material : model.materials) {
    material_data.push_back({
        .albedo_idx = resident.images.at(material.albedo_idx).sampled_index().value(),
        .normal_idx = resident.images.at(material.normal_idx).sampled_index().value(),
    });
  }
  mesh_data.reserve(model.meshes.size());
  for (const auto& mesh : model.meshes) {
    mesh_data.push_back({mesh.material_idx, mesh.meshlet_base, mesh.meshlet_count});
  }
  for (const auto& position : positions) {
    const auto model_transform =
        math::set_translation(math::identity3x4(), float3{position.x, position.y, position.z});
    for (const auto& item : model.mesh_draws) {
      const auto& mesh = model.meshes.at(item.mesh_idx);
      FATAL_IF(instance_data.size() >= UINT32_MAX || work.size() > UINT32_MAX - mesh.meshlet_count,
               "Static model exceeds 32-bit draw limits");
      const auto id = static_cast<uint32>(instance_data.size());
      instance_data.push_back(
          {.transform = model_transform * item.transform, .mesh_id = item.mesh_idx});
      for (uint32 i = 0; i < mesh.meshlet_count; ++i) {
        work.push_back({id, mesh.meshlet_base + i});
      }
    }
  }
  resident.mesh_instance_count = instance_data.size();

  // All static geometry has one lifetime. Reserve one aligned range per stream.
  const auto aligned_bytes = []<typename T>(const std::vector<T>& stream) {
    return (stream.size() * sizeof(T) + 15) & ~size_t{15};
  };
  resident.geometry = gpu::create_gpu_heap(
      device_,
      aligned_bytes(model.vertices) + aligned_bytes(model.indices) + aligned_bytes(instance_data) +
          aligned_bytes(mesh_data) + aligned_bytes(material_data) + aligned_bytes(model.meshlets) +
          aligned_bytes(model.meshlet_vertices) + aligned_bytes(model.meshlet_triangles) +
          aligned_bytes(work),
      gpu::MemoryType::gpu_only);
  FATAL_IF(!resident.geometry.owner, "Static model heap allocation failed");
  gpu::BumpAllocator storage(resident.geometry.range);
  const auto upload_stream = [&]<typename T>(const std::vector<T>& stream) {
    const auto allocation = storage.allocate<T>(stream.size());
    FATAL_IF(!allocation.gpu, "Static model stream allocation failed");
    uploads.upload_buffer(gpu::gpu_range(allocation), {stream.data(), stream.size() * sizeof(T)});
    return allocation;
  };
  resident.indices = gpu::gpu_range(upload_stream(model.indices));
  resident.geometry_alloc = geometry_manager_.allocate(
      uploads, model.vertices, model.indices, mesh_data, model.meshlet_triangles,
      model.meshlet_vertices, model.meshlets, instance_data),
  resident.data = {
      .materials = upload_stream(material_data).gpu,
      .candidates = upload_stream(work).gpu,
      .candidate_count = static_cast<uint32>(work.size()),
  };
}

void Renderer::draw_static_models(gpu::CommandBuffer* commands, gpu::BumpAllocator& scratch,
                                  const float4x4& view_projection) const {
  const auto frustum_planes = make_frustum_planes(view_projection);
  for (const auto& model : resident_models_) {
    const StaticModel& data = model->data;
    const auto root = scratch.allocate_root<MeshletPassRoot>();
    FATAL_IF(!root.cpu, "No room for mesh root");
    ASSERT(model->geometry_alloc.vertices.range.gpu, "No vertex allocation");
    *root.cpu = {.view_proj = view_projection,
                 .vertices = model->geometry_alloc.vertices.range.gpu,
                 .instances = model->geometry_alloc.instance_datas.range.gpu,
                 .meshes = model->geometry_alloc.meshes.range.gpu,
                 .materials = data.materials,
                 .meshlets = model->geometry_alloc.meshlets.range.gpu,
                 .meshlet_vertices = model->geometry_alloc.meshlet_vertices.range.gpu,
                 .meshlet_triangles = model->geometry_alloc.meshlet_triangles.range.gpu,
                 .candidates = data.candidates,
                 .candidate_count = data.candidate_count};
    for (size_t i = 0; i < frustum_planes.size(); ++i) {
      root.cpu->frustum_planes[i] = frustum_planes[i];
    }
    gpu::draw_meshlets(commands, root.gpu,
                       {1 + (data.candidate_count - 1) / MESHLET_TASK_GROUP_SIZE, 1, 1});
  }
}

} // namespace gfx
