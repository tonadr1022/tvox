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

Renderer::ResidentModel::~ResidentModel() {
  gpu::destroy_gpu_heap(geometry);
}

void Renderer::upload_static_model(gpu::UploadQueue& uploads, ResidentModel& resident,
                                   const ImportedModel& model) {
  std::vector<InstanceGPUData> instance_data;
  std::vector<MeshletWorkItem> meshlet_work_items;
  std::vector<Mesh2GPUData> mesh_data;
  std::vector<MaterialGPUData> material_data;
  std::vector<MeshletRange> meshlet_ranges;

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

    for (uint32_t i = 0; i < mesh.meshlet_count; ++i) {
      meshlet_work_items.push_back(MeshletWorkItem{
          .instance_id = instance_idx,
          .meshlet_idx_in_instance = i,
      });
    }
  }

  resident.mesh_instance_count = instance_data.size();

  // All static geometry has one lifetime. Reserve one aligned range per stream.
  const auto aligned_bytes = []<typename T>(const std::vector<T>& stream) {
    return (stream.size() * sizeof(T) + 15) & ~size_t{15};
  };

  resident.geometry =
      gpu::create_gpu_heap(device_,
                           aligned_bytes(material_data) + aligned_bytes(meshlet_work_items) +
                               aligned_bytes(meshlet_ranges) +
                               aligned_bytes(meshlet_work_items), // scratch meshlet_work_items
                           gpu::MemoryType::gpu_only);
  FATAL_IF(!resident.geometry.owner, "Static model heap allocation failed");
  gpu::BumpAllocator storage(resident.geometry.range);
  const auto upload_stream = [&]<typename T>(const std::vector<T>& stream) {
    const auto allocation = storage.allocate<T>(stream.size());
    FATAL_IF(!allocation.gpu, "Static model stream allocation failed");
    uploads.upload_buffer(gpu::gpu_range(allocation), {stream.data(), stream.size() * sizeof(T)});
    return allocation;
  };

  // TODO: store this
  auto material_alloc = material_buffer_.allocate(material_data);

  uploads.upload_buffer(gpu::gpu_range(material_alloc.range),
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
      .meshlet_work_items = upload_stream(meshlet_work_items),
      .meshlet_ranges = upload_stream(meshlet_ranges),
      .scratch_meshlet_work_items = storage.allocate<MeshletWorkItem>(meshlet_work_items.size()),
      .meshlet_work_item_cnt = static_cast<uint32>(meshlet_work_items.size()),
      .meshlet_range_cnt = static_cast<uint32>(meshlet_ranges.size()),
  };
}

void Renderer::draw_static_models([[maybe_unused]] gpu::CommandBuffer* commands,
                                  [[maybe_unused]] gpu::BumpAllocator& scratch,
                                  [[maybe_unused]] const float4x4& view_projection) const {
  ASSERT(false);
}

void Renderer::draw_static_models2(gpu::CommandBuffer* commands, gpu::BumpAllocator& scratch,
                                   const float4x4& view_projection,
                                   gpu::GpuCpuRange<MeshDispatchParams> draw_buf) const {
  const auto root = scratch.allocate_root<Meshlet2PassRoot>();
  FATAL_IF(!root.cpu, "No room for mesh root");
  FATAL_IF(resident_models_.empty(), "No resident models");
  const auto& model = *resident_models_.front();

  ASSERT(material_buffer_.heaps_[0].heap.range.gpu, "No material allocation");
  *root.cpu = Meshlet2PassRoot{
      .view_proj = view_projection,
      .materials = reinterpret_cast<MaterialGPUData*>(material_buffer_.heaps_[0].heap.range.gpu),
      .meshlet_work_items = data_.meshlet_work_items.gpu,
      .instances = model.geometry_alloc.instance_datas.range.gpu,
      .meshes = model.geometry_alloc.meshes.range.gpu,
  };

  if (true) {
    root.cpu->meshlet_work_items = data_.scratch_meshlet_work_items.gpu;
  }
  gpu::draw_meshlets_indirect(commands, root.gpu, gpu::gpu_range(draw_buf));
  // gpu::draw_meshlets(commands, root.gpu, {data_.meshlet_work_item_cnt, 1, 1});
}

} // namespace gfx
