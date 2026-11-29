#include "ModelLoad.hpp"
#include "core/Logger.hpp"
#include "graphics/util/UploadQueue.hpp"

#define CGLTF_IMPLEMENTATION
#include "cgltf.h"
#include <glm/gtc/type_ptr.hpp>

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image/stb_image.h"

#include <algorithm>
#include <functional>
#include <meshoptimizer.h>

namespace gfx {

namespace {
const char* cgltf_result_to_string(cgltf_result result) {
  switch (result) {
  case cgltf_result_success:
    return "cgltf_result_success";
  case cgltf_result_data_too_short:
    return "cgltf_result_data_too_short";
  case cgltf_result_unknown_format:
    return "cgltf_result_unknown_format";
  case cgltf_result_invalid_json:
    return "cgltf_result_invalid_json";
  case cgltf_result_invalid_gltf:
    return "cgltf_result_invalid_gltf";
  case cgltf_result_invalid_options:
    return "cgltf_result_invalid_options";
  case cgltf_result_file_not_found:
    return "cgltf_result_file_not_found";
  case cgltf_result_io_error:
    return "cgltf_result_io_error";
  case cgltf_result_out_of_memory:
    return "cgltf_result_out_of_memory";
  case cgltf_result_legacy_gltf:
    return "cgltf_result_legacy_gltf";
  case cgltf_result_max_enum:
    return "cgltf_result_max_enum";
    break;
  }
  FATAL_IF(0);
}

struct ImageLoad {
  uint32_t x{}, y{}, z{};
  void* data;
};

std::optional<ImageLoad> load_image(const std::filesystem::path& path) {
  std::optional<ImageLoad> result{};
  int x{}, y{}, channels{};
  void* data = stbi_load(path.c_str(), &x, &y, &channels, 4);
  if (!data) {
    return result;
  }
  return result;
}

} // namespace

Model load_model(rhi::Device& device, UploadQueue& upload_queue,
                 IndexAllocator& texture_descriptor_index_allocator,
                 const std::filesystem::path& path) {
  Model model;
  auto parent_dir = path.parent_path();

  cgltf_options options{};
  cgltf_data* data{};
  cgltf_result result = cgltf_parse_file(&options, path.string().c_str(), &data);
  if (result != cgltf_result_success) {
    LERROR("Failed to load gltf model: {}", cgltf_result_to_string(result));
    return model;
  }

  result = cgltf_load_buffers(&options, data, path.string().c_str());
  if (result != cgltf_result_success) {
    LERROR("Failed to load gltf buffers: {}", cgltf_result_to_string(result));
    return model;
  }

  if (data->scenes_count == 0) {
    LERROR("no scenes in model");
    return model;
  }

  std::vector<float> scratch;
  auto& vertices = model.vertices;
  auto& indices = model.indices;
  std::vector<std::vector<uint32_t>> primitive_indices_for_mesh(data->meshes_count);
  for (size_t mesh_i = 0; mesh_i < data->meshes_count; mesh_i++) {
    const auto& mesh = data->meshes[mesh_i];
    for (size_t primitive_i = 0; primitive_i < mesh.primitives_count; primitive_i++) {
      const auto& primitive = mesh.primitives[primitive_i];
      uint32_t vertex_count{};
      uint32_t vertex_offset_idx = vertices.size();

      const cgltf_accessor* pos_accessor =
          cgltf_find_accessor(&primitive, cgltf_attribute_type_position, 0);
      if (pos_accessor) {
        vertex_count = pos_accessor->count;
        vertices.resize(vertices.size() + pos_accessor->count);
        scratch.resize(pos_accessor->count * 4);
        if (cgltf_num_components(pos_accessor->type) != 3) {
          continue;
        }
        cgltf_accessor_unpack_floats(pos_accessor, scratch.data(), 3 * pos_accessor->count);
        for (size_t i = 0; i < pos_accessor->count; i++) {
          vertices[vertex_offset_idx + i].position.x = scratch[i * 3];
          vertices[vertex_offset_idx + i].position.y = scratch[i * 3 + 1];
          vertices[vertex_offset_idx + i].position.z = scratch[i * 3 + 2];
        }
      } else {
        continue;
      }

      const cgltf_accessor* tex_coord_accessor =
          cgltf_find_accessor(&primitive, cgltf_attribute_type_texcoord, 0);
      if (tex_coord_accessor) {

        if (cgltf_num_components(tex_coord_accessor->type) != 2) {
          continue;
        }
        cgltf_accessor_unpack_floats(tex_coord_accessor, scratch.data(),
                                     2 * tex_coord_accessor->count);
        for (size_t i = 0; i < tex_coord_accessor->count; i++) {
          vertices[vertex_offset_idx + i].uv.x = scratch[i * 2];
          vertices[vertex_offset_idx + i].uv.y = scratch[i * 2 + 1];
        }
      }

      const auto* index_accessor = primitive.indices;
      uint32_t index_offset_idx{};
      uint32_t index_count{};
      if (index_accessor) {
        index_offset_idx = indices.size();
        index_count = index_accessor->count;
        indices.resize(indices.size() + index_accessor->count);
        ASSERT(cgltf_accessor_unpack_indices(primitive.indices, indices.data() + index_offset_idx,
                                             sizeof(uint32_t),
                                             index_accessor->count) == index_accessor->count);
        for (size_t i = 0; i < index_accessor->count; i++) {
          indices[index_offset_idx + i] += vertex_offset_idx;
        }
      }

      // TODO: default material
      ASSERT(primitive.material);
      model.meshes.emplace_back(Mesh{
          .vertex_offset_idx = vertex_offset_idx,
          .vertex_count = vertex_count,
          .index_offset_idx = index_offset_idx,
          .index_count = index_count,
          .material_idx = static_cast<uint32_t>(primitive.material - data->materials),
      });
      primitive_indices_for_mesh[mesh_i].push_back(static_cast<uint32_t>(model.meshes.size() - 1));
    }
  }

  constexpr size_t k_max_meshlet_vertices = 64;
  constexpr size_t k_max_meshlet_triangles = 126;
  for (Mesh& mesh : model.meshes) {
    FATAL_IF(mesh.index_count % 3 != 0, "Mesh index count is not a triangle list");
    mesh.meshlet_base = static_cast<uint32_t>(model.meshlets.size());
    if (mesh.index_count == 0) {
      continue;
    }

    const size_t max_meshlet_count = meshopt_buildMeshletsBound(
        mesh.index_count, k_max_meshlet_vertices, k_max_meshlet_triangles);
    std::vector<meshopt_Meshlet> built_meshlets(max_meshlet_count);
    std::vector<uint32_t> built_vertices(max_meshlet_count * k_max_meshlet_vertices);
    std::vector<uint8_t> built_triangles(max_meshlet_count * k_max_meshlet_triangles * 3);
    const size_t meshlet_count = meshopt_buildMeshlets(
        built_meshlets.data(), built_vertices.data(), built_triangles.data(),
        indices.data() + mesh.index_offset_idx, mesh.index_count, &vertices.front().position.x,
        vertices.size(), sizeof(Vertex), k_max_meshlet_vertices, k_max_meshlet_triangles, 0.25f);
    FATAL_IF(meshlet_count == 0, "Meshoptimizer returned no meshlets for indexed geometry");

    const meshopt_Meshlet& last_meshlet = built_meshlets[meshlet_count - 1];
    built_vertices.resize(last_meshlet.vertex_offset + last_meshlet.vertex_count);
    built_triangles.resize(last_meshlet.triangle_offset + last_meshlet.triangle_count * 3);
    built_meshlets.resize(meshlet_count);
    mesh.meshlet_count = static_cast<uint32_t>(meshlet_count);

    for (const meshopt_Meshlet& built_meshlet : built_meshlets) {
      meshopt_optimizeMeshlet(&built_vertices[built_meshlet.vertex_offset],
                              &built_triangles[built_meshlet.triangle_offset],
                              built_meshlet.triangle_count, built_meshlet.vertex_count);
      const meshopt_Bounds bounds = meshopt_computeMeshletBounds(
          &built_vertices[built_meshlet.vertex_offset],
          &built_triangles[built_meshlet.triangle_offset], built_meshlet.triangle_count,
          &vertices.front().position.x, vertices.size(), sizeof(Vertex));

      MeshletGPUData& meshlet = model.meshlets.emplace_back(MeshletGPUData{
          .vertex_offset = static_cast<uint32_t>(model.meshlet_vertices.size()),
          .triangle_offset = static_cast<uint32_t>(model.meshlet_triangles.size()),
          .vertex_count = built_meshlet.vertex_count,
          .triangle_count = built_meshlet.triangle_count,
          .center_radius = {bounds.center[0], bounds.center[1], bounds.center[2], bounds.radius},
      });
      (void)meshlet;

      model.meshlet_vertices.insert(
          model.meshlet_vertices.end(), built_vertices.begin() + built_meshlet.vertex_offset,
          built_vertices.begin() + built_meshlet.vertex_offset + built_meshlet.vertex_count);
      for (size_t triangle_idx = 0; triangle_idx < built_meshlet.triangle_count; ++triangle_idx) {
        const size_t triangle_offset = built_meshlet.triangle_offset + triangle_idx * 3;
        model.meshlet_triangles.emplace_back(MeshletTriangle{
            .x = built_triangles[triangle_offset],
            .y = built_triangles[triangle_offset + 1],
            .z = built_triangles[triangle_offset + 2],
        });
      }
    }
  }

  const cgltf_scene& scene = data->scenes[0];
  std::function<void(const cgltf_node&, const glm::mat4&)> process_node =
      [&](const cgltf_node& node, const glm::mat4& parent_transform) {
        float local_transform_values[16];
        cgltf_node_transform_local(&node, local_transform_values);
        const glm::mat4 local_transform = glm::make_mat4(local_transform_values);
        const glm::mat4 world_transform = parent_transform * local_transform;

        if (node.mesh) {
          const size_t mesh_idx = static_cast<size_t>(node.mesh - data->meshes);
          for (const uint32_t primitive_idx : primitive_indices_for_mesh[mesh_idx]) {
            model.draws.emplace_back(ModelDraw{
                .mesh_idx = primitive_idx,
                .transform = world_transform,
            });
          }
        }

        for (size_t child_idx = 0; child_idx < node.children_count; ++child_idx) {
          process_node(*node.children[child_idx], world_transform);
        }
      };

  for (size_t node_idx = 0; node_idx < scene.nodes_count; ++node_idx) {
    process_node(*scene.nodes[node_idx], glm::mat4{1.0f});
  }

  for (size_t image_i = 0; image_i < data->images_count; image_i++) {
    const auto& image = data->images[image_i];
    auto& texture = model.textures.emplace_back();
    int x{}, y{}, channels{};
    auto dir = parent_dir / image.uri;
    int desired_channels = 4;
    void* data = stbi_load(dir.string().c_str(), &x, &y, &channels, desired_channels);
    ASSERT(data);
    uint32_t mip_count = 1;
    for (auto mip_width = static_cast<uint32_t>(x), mip_height = static_cast<uint32_t>(y);
         mip_width > 1 || mip_height > 1; mip_count++) {
      mip_width = std::max(1u, mip_width / 2);
      mip_height = std::max(1u, mip_height / 2);
    }
    TextureUploadDesc upload_desc{
        .src_size = {x, y, 1},
        .data = data,
        .array_layers = 1,
        .mip_count = mip_count,
        .bytes_per_row = static_cast<uint32_t>(x * desired_channels),
        .generate_mipmaps = true,
    };
    device.create_texture(texture, rhi::TextureDesc{
                                       .width = static_cast<uint32_t>(x),
                                       .height = static_cast<uint32_t>(y),
                                       .depth = 1,
                                       .array_length = 1,
                                       .mip_count = mip_count,
                                       .format = rhi::Format::Rgba8Unorm,
                                       .usage = rhi::TextureUsage::ShaderRead,
                                   });
    upload_queue.upload_to_texture(texture, upload_desc);
    texture.index = texture_descriptor_index_allocator.alloc();
    device.write_texture_desc({.texture_type = texture.desc.type}, texture, texture.index);
    stbi_image_free(data);
  }

  for (size_t material_i = 0; material_i < data->materials_count; material_i++) {
    const cgltf_material& material = data->materials[material_i];
    FATAL_IF(!material.has_pbr_metallic_roughness);
    const cgltf_texture* base_color_tex =
        material.pbr_metallic_roughness.base_color_texture.texture;
    FATAL_IF(!base_color_tex);
    const cgltf_image* image = base_color_tex->image;
    FATAL_IF(!image);
    FATAL_IF(image < data->images);
    auto& loaded_texture = model.textures[image - data->images];

    model.materials.emplace_back(Material{.albedo_idx = loaded_texture.index});
  }

  cgltf_free(data);

  return model;
}

} // namespace gfx
