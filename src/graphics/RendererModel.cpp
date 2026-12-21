#include "ModelLoad.hpp"
#include "NoGraphicsAPI/NoGraphicsAPI.hpp"
#include "NoGraphicsAPI/types.h"
#include "NoGraphicsAPIUtility/bump_allocator.hpp"
#include "NoGraphicsAPIUtility/shader_types.h"
#include "NoGraphicsAPIUtility/upload_queue.hpp"
#include "Renderer.hpp"
#include "core/Assert.hpp"
#include "instance_data_shared.h"
#include "meshlet2_shared.h"
#include "meshlet_shared.h"
#include <NoGraphicsAPIUtility/math.hpp>
#include <array>
#include <cstddef>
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

Renderer::Model::~Model() {
  gpu::destroy_gpu_heap(geometry);
}

void Renderer::upload_static_model(gpu::UploadQueue& uploads, Model& resident,
                                   const ImportedModel& model) {
  std::vector<InstanceGPUData> instance_data;
  std::vector<Mesh2GPUData> mesh_data;
  std::vector<MaterialGPUData> material_data;
  std::vector<MeshletRange> meshlet_ranges;
  uint32 meshlet_work_item_count{};

  material_data.reserve(model.materials.size());
  for (const auto& material : model.materials) {
    material_data.push_back({
        .albedo_idx = resident.images.at(material.albedo_idx).sampled_index().value(),
        .normal_idx = resident.images.at(material.normal_idx).sampled_index().value(),
    });
  }
  mesh_data.resize(model.meshes.size());
  instance_data.resize(model.mesh_draws.size());
  resident.geometry_alloc =
      geometry_manager_.allocate(model.vertices, model.indices, mesh_data, model.meshlet_triangles,
                                 model.meshlet_vertices, model.meshlets, instance_data);

  for (size_t i = 0; i < model.meshes.size(); ++i) {
    const auto& mesh = model.meshes.at(i);
    mesh_data[i] = Mesh2GPUData{
        .meshlets = resident.geometry_alloc.meshlets.range.gpu + mesh.meshlet_base,
        .meshlet_vertices = resident.geometry_alloc.meshlet_vertices.range.gpu,
        .meshlet_triangles = resident.geometry_alloc.meshlet_triangles.range.gpu,
        .vertices = resident.geometry_alloc.vertices.range.gpu,
        .material_id = mesh.material_idx,
        .meshlet_count = mesh.meshlet_count,
    };
  }

  for (uint32_t instance_idx = 0; instance_idx < model.mesh_draws.size(); ++instance_idx) {
    const auto& item = model.mesh_draws.at(instance_idx);
    const auto& mesh = model.meshes.at(item.mesh_idx);
    instance_data[instance_idx] = {.transform = item.transform, .mesh_id = item.mesh_idx};

    for (uint32_t work_item_i = 0; work_item_i < mesh.meshlet_count;
         work_item_i += MESHLET2_TASK_GROUP_SIZE) {
      meshlet_ranges.push_back(MeshletRange{
          .instance_id = instance_idx,
          .meshlet_base_id_in_instance = work_item_i,
          .meshlet_count =
              std::min<uint32>(MESHLET2_TASK_GROUP_SIZE, mesh.meshlet_count - work_item_i),
      });
    }

    meshlet_work_item_count += mesh.meshlet_count;
  }

  resident.mesh_instance_count = instance_data.size();

  // All static geometry has one lifetime. Reserve one aligned range per stream.
  const size_t range_bytes = (meshlet_ranges.size() * sizeof(MeshletRange) + 15) & ~size_t{15};
  resident.geometry = gpu::create_gpu_heap(device_, range_bytes, gpu::MemoryType::gpu_only);
  FATAL_IF(!resident.geometry.owner, "Static model heap allocation failed");
  gpu::BumpAllocator storage(resident.geometry.range);
  const auto upload_stream = [&]<typename T>(const std::vector<T>& stream) {
    const auto allocation = storage.allocate<T>(stream.size());
    FATAL_IF(!allocation.gpu, "Static model stream allocation failed");
    uploads.upload_buffer(gpu::gpu_range(allocation), {stream.data(), stream.size() * sizeof(T)});
    return allocation;
  };

  resident.material_alloc = material_mgr_.allocate(material_data);

  uploads.upload_buffer(gpu::gpu_range(resident.material_alloc.range),
                        {material_data.data(), material_data.size() * sizeof(MaterialGPUData)});

  uploads.upload_buffer(gpu::gpu_range(resident.geometry_alloc.vertices.range),
                        {model.vertices.data(), model.vertices.size() * sizeof(Vertex)});
  uploads.upload_buffer(gpu::gpu_range(resident.geometry_alloc.indices.range),
                        {model.indices.data(), model.indices.size() * sizeof(uint32)});
  uploads.upload_buffer(
      gpu::gpu_range(resident.geometry_alloc.meshlet_vertices.range),
      {model.meshlet_vertices.data(), model.meshlet_vertices.size() * sizeof(uint32)});
  uploads.upload_buffer(
      gpu::gpu_range(resident.geometry_alloc.meshlet_triangles.range),
      {model.meshlet_triangles.data(), model.meshlet_triangles.size() * sizeof(MeshletTriangle)});
  uploads.upload_buffer(gpu::gpu_range(resident.geometry_alloc.meshlets.range),
                        {model.meshlets.data(), model.meshlets.size() * sizeof(MeshletGPUData)});
  uploads.upload_buffer(gpu::gpu_range(resident.geometry_alloc.instance_datas.range),
                        {instance_data.data(), instance_data.size() * sizeof(InstanceGPUData)});
  ASSERT(!mesh_data.empty());
  uploads.upload_buffer(gpu::gpu_range(resident.geometry_alloc.meshes.range),
                        {mesh_data.data(), mesh_data.size() * sizeof(Mesh2GPUData)});
  data_ = {
      .meshlet_ranges = storage.allocate<MeshletRange>(meshlet_ranges.size()),
      // .meshlet_ranges = upload_stream(meshlet_ranges),
      .meshlet_work_item_cnt = meshlet_work_item_count,
      .meshlet_range_cnt = static_cast<uint32>(meshlet_ranges.size()),
  };
}

} // namespace gfx
