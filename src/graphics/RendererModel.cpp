#include "ModelLoad.hpp"
#include "NoGraphicsAPI/NoGraphicsAPI.hpp"
#include "NoGraphicsAPI/types.h"
#include "NoGraphicsAPIUtility/upload_queue.hpp"
#include "Renderer.hpp"
#include "core/Assert.hpp"
#include "instance_data_shared.h"
#include "meshlet_pass_shared.h"
#include "meshlet_shared.h"
#include <NoGraphicsAPIUtility/math.hpp>
#include <cstddef>
#include <vector>

namespace gfx {

void Renderer::upload_static_model(gpu::UploadQueue& uploads, Model& resident,
                                   const ImportedModel& model) {
  std::vector<InstanceGPUData> instances;
  std::vector<MeshGPUData> meshes;
  std::vector<MaterialGPUData> materials;
  uint32 meshlet_range_max_count{};

  materials.reserve(model.materials.size());
  for (const auto& material : model.materials) {
    materials.push_back({
        .albedo_idx = resident.images.at(material.albedo_idx).sampled_index().value(),
        .normal_idx = resident.images.at(material.normal_idx).sampled_index().value(),
    });
  }

  meshes.resize(model.meshes.size());
  instances.resize(model.mesh_draws.size());
  resident.geometry_alloc =
      geometry_manager_.allocate(model.vertices, model.indices, meshes, model.meshlet_triangles,
                                 model.meshlet_vertices, model.meshlets, instances);

  for (size_t i = 0; i < model.meshes.size(); ++i) {
    const auto& mesh = model.meshes.at(i);
    meshes[i] = MeshGPUData{
        .meshlets = resident.geometry_alloc.meshlets.range.gpu + mesh.meshlet_base,
        .meshlet_vertices = resident.geometry_alloc.meshlet_vertices.range.gpu,
        .meshlet_triangles = resident.geometry_alloc.meshlet_triangles.range.gpu,
        .vertices = resident.geometry_alloc.vertices.range.gpu,
        .material_id = mesh.material_idx,
        .meshlet_count = mesh.meshlet_count,
    };
  }

  uint32 meshlet_range_count{};
  for (uint32 instance_idx = 0; instance_idx < model.mesh_draws.size(); ++instance_idx) {
    const auto& item = model.mesh_draws.at(instance_idx);
    const auto& mesh = model.meshes.at(item.mesh_idx);
    instances[instance_idx] = {.transform = item.transform, .mesh_id = item.mesh_idx};

    meshlet_range_count +=
        (mesh.meshlet_count + (MESHLET2_TASK_GROUP_SIZE - 1)) / MESHLET2_TASK_GROUP_SIZE;
    meshlet_range_max_count += mesh.meshlet_count;
  }

  resident.mesh_instance_count = instances.size();

  resident.material_alloc = material_mgr_.allocate(materials);

  uploads.upload_buffer(gpu::gpu_range(resident.material_alloc.range),
                        {materials.data(), materials.size() * sizeof(MaterialGPUData)});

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
                        {instances.data(), instances.size() * sizeof(InstanceGPUData)});
  ASSERT(!meshes.empty());
  uploads.upload_buffer(gpu::gpu_range(resident.geometry_alloc.meshes.range),
                        {meshes.data(), meshes.size() * sizeof(MeshGPUData)});
  resident.meshlet_draw_count = meshlet_range_max_count;
  resident.meshlet_range_max_count = meshlet_range_count;
}

} // namespace gfx
