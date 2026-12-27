#include "ModelLoad.hpp"
#include "App.hpp"
#include "NoGraphicsAPIUtility/shader_types.h"
#include "graphics/Renderer.hpp"
#include "meshlet_shared.h"
#include "vertex_shared.h"
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <memory>
#include <string>
#include <vector>

#define CGLTF_IMPLEMENTATION
#include "cgltf.h"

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
  }
  return "unknown cgltf result";
}
} // namespace

std::expected<ModelUploadData, std::string>
load_static_gltf_model(const std::filesystem::path& path) {
  ModelUploadData model;
  const auto parent_dir = path.parent_path();

  const cgltf_options options{};
  cgltf_data* data{};
  cgltf_result result = cgltf_parse_file(&options, path.string().c_str(), &data);
  if (result != cgltf_result_success) {
    return std::unexpected(
        std::format("Cannot parse {}: {}", path.string(), cgltf_result_to_string(result)));
  }
  const std::unique_ptr<cgltf_data, decltype(&cgltf_free)> owner(data, cgltf_free);
  result = cgltf_load_buffers(&options, data, path.c_str());
  if (result != cgltf_result_success) {
    return std::unexpected(std::format("Cannot load buffers for {}: {}", path.string(),
                                       cgltf_result_to_string(result)));
  }
  if (!data->scenes_count || cgltf_validate(data) != cgltf_result_success) {
    return std::unexpected(std::format("Invalid glTF scene: {}", path.string()));
  }

  std::vector<float> scratch;
  auto& vertices = model.vertices;
  auto& indices = model.indices;
  std::vector<std::vector<uint32>> primitive_indices_for_mesh(data->meshes_count);
  for (size_t mesh_i = 0; mesh_i < data->meshes_count; mesh_i++) {
    const auto& mesh = data->meshes[mesh_i];
    for (size_t primitive_i = 0; primitive_i < mesh.primitives_count; primitive_i++) {
      const auto& primitive = mesh.primitives[primitive_i];
      const auto* positions = cgltf_find_accessor(&primitive, cgltf_attribute_type_position, 0);
      const auto* texcoords = cgltf_find_accessor(&primitive, cgltf_attribute_type_texcoord, 0);
      const auto* elements = primitive.indices;
      if (primitive.type != cgltf_primitive_type_triangles || !positions ||
          positions->type != cgltf_type_vec3 || !positions->count || !elements ||
          !elements->count || elements->count % 3 != 0) {
        return std::unexpected(
            std::format("Expected indexed triangles in mesh {} primitive {}", mesh_i, primitive_i));
      }
      if (positions->count > UINT32_MAX - vertices.size() ||
          elements->count > UINT32_MAX - indices.size()) {
        return std::unexpected("Geometry exceeds 32-bit indexing");
      }
      const auto vertex_offset_idx = static_cast<uint32>(vertices.size());
      const auto vertex_count = static_cast<uint32>(positions->count);
      vertices.resize(vertices.size() + vertex_count);
      scratch.resize(positions->count * 3);
      if (cgltf_accessor_unpack_floats(positions, scratch.data(), scratch.size()) !=
          scratch.size()) {
        return std::unexpected("Cannot unpack positions");
      }
      for (size_t i = 0; i < vertex_count; ++i) {
        vertices[vertex_offset_idx + i].position = {scratch[i * 3], scratch[i * 3 + 1],
                                                    scratch[i * 3 + 2]};
      }
      if (texcoords) {
        if (texcoords->type != cgltf_type_vec2 || texcoords->count != vertex_count) {
          return std::unexpected("Invalid texcoords");
        }
        scratch.resize(texcoords->count * 2);
        if (cgltf_accessor_unpack_floats(texcoords, scratch.data(), scratch.size()) !=
            scratch.size()) {
          return std::unexpected("Cannot unpack texcoords");
        }
        for (size_t i = 0; i < vertex_count; ++i) {
          vertices[vertex_offset_idx + i].uv = {scratch[i * 2], scratch[i * 2 + 1]};
        }
      }
      const auto index_offset_idx = static_cast<uint32>(indices.size());
      const auto index_count = static_cast<uint32>(elements->count);
      indices.resize(indices.size() + index_count);
      const auto unpacked = cgltf_accessor_unpack_indices(
          elements, indices.data() + index_offset_idx, sizeof(uint32), index_count);
      if (unpacked != index_count) {
        return std::unexpected("Cannot unpack indices");
      }
      for (size_t i = 0; i < index_count; ++i) {
        if (indices[index_offset_idx + i] >= vertex_count) {
          return std::unexpected(std::format("Index outside vertex range in mesh {} primitive {}",
                                             mesh_i, primitive_i));
        }
        indices[index_offset_idx + i] += vertex_offset_idx;
      }

      if (!primitive.material) {
        return std::unexpected("Expected a textured glTF material");
      }
      model.meshes.emplace_back(Mesh{
          .vertex_offset_idx = vertex_offset_idx,
          .vertex_count = vertex_count,
          .index_offset_idx = index_offset_idx,
          .index_count = index_count,
          .material_idx = static_cast<uint32>(primitive.material - data->materials),
      });
      primitive_indices_for_mesh[mesh_i].push_back(static_cast<uint32>(model.meshes.size() - 1));
    }
  }

  constexpr size_t k_max_meshlet_vertices = MESHLET_MAX_VERTICES;
  constexpr size_t k_max_meshlet_triangles = MESHLET_MAX_TRIANGLES;
  for (Mesh& mesh : model.meshes) {

    mesh.meshlet_base = static_cast<uint32>(model.meshlets.size());

    const size_t max_meshlet_count = meshopt_buildMeshletsBound(
        mesh.index_count, k_max_meshlet_vertices, k_max_meshlet_triangles);
    std::vector<meshopt_Meshlet> built_meshlets(max_meshlet_count);
    std::vector<uint32> built_vertices(max_meshlet_count * k_max_meshlet_vertices);
    std::vector<uint8_t> built_triangles(max_meshlet_count * k_max_meshlet_triangles * 3);
    const size_t meshlet_count = meshopt_buildMeshlets(
        built_meshlets.data(), built_vertices.data(), built_triangles.data(),
        indices.data() + mesh.index_offset_idx, mesh.index_count, &vertices.front().position.x,
        vertices.size(), sizeof(Vertex), k_max_meshlet_vertices, k_max_meshlet_triangles, 0.25f);
    if (meshlet_count == 0) {
      return std::unexpected("Meshoptimizer returned no meshlets for indexed geometry");
    }

    const meshopt_Meshlet& last_meshlet = built_meshlets[meshlet_count - 1];
    built_vertices.resize(last_meshlet.vertex_offset + last_meshlet.vertex_count);
    built_triangles.resize(last_meshlet.triangle_offset + last_meshlet.triangle_count * 3);
    built_meshlets.resize(meshlet_count);
    mesh.meshlet_count = static_cast<uint32>(meshlet_count);

    for (const meshopt_Meshlet& built_meshlet : built_meshlets) {
      meshopt_optimizeMeshlet(&built_vertices[built_meshlet.vertex_offset],
                              &built_triangles[built_meshlet.triangle_offset],
                              built_meshlet.triangle_count, built_meshlet.vertex_count);
      const meshopt_Bounds bounds = meshopt_computeMeshletBounds(
          &built_vertices[built_meshlet.vertex_offset],
          &built_triangles[built_meshlet.triangle_offset], built_meshlet.triangle_count,
          &vertices.front().position.x, vertices.size(), sizeof(Vertex));

      const uint32 packed_counts = (built_meshlet.vertex_count & 0xFFFFu) |
                                   ((built_meshlet.triangle_count & 0xFFFFu) << 16u);
      const uint32 packed_cone =
          static_cast<uint32>(static_cast<uint8_t>(bounds.cone_axis_s8[0])) |
          (static_cast<uint32>(static_cast<uint8_t>(bounds.cone_axis_s8[1])) << 8u) |
          (static_cast<uint32>(static_cast<uint8_t>(bounds.cone_axis_s8[2])) << 16u) |
          (static_cast<uint32>(static_cast<uint8_t>(bounds.cone_cutoff_s8)) << 24u);

      model.meshlets.emplace_back(MeshletGPUData{
          .vertex_offset = static_cast<uint32>(model.meshlet_vertices.size()),
          .triangle_offset = static_cast<uint32>(model.meshlet_triangles.size()),
          .packed_counts = packed_counts,
          .cone_axis_cutoff = packed_cone,
          .center_radius = {bounds.center[0], bounds.center[1], bounds.center[2], bounds.radius},
      });

      model.meshlet_vertices.insert(
          model.meshlet_vertices.end(), built_vertices.begin() + built_meshlet.vertex_offset,
          built_vertices.begin() + built_meshlet.vertex_offset + built_meshlet.vertex_count);
      for (size_t triangle_idx = 0; triangle_idx < built_meshlet.triangle_count; ++triangle_idx) {
        const size_t triangle_offset = built_meshlet.triangle_offset + triangle_idx * 3;
        model.meshlet_triangles.emplace_back(MeshletTriangle{
            .packed_indices = static_cast<uint32>(built_triangles[triangle_offset]) |
                              (static_cast<uint32>(built_triangles[triangle_offset + 1]) << 8u) |
                              (static_cast<uint32>(built_triangles[triangle_offset + 2]) << 16u),
        });
      }
    }
  }

  const cgltf_scene& scene = data->scene ? *data->scene : data->scenes[0];
  std::function<void(const cgltf_node&, const float3x4&)> process_node =
      [&](const cgltf_node& node, const float3x4& parent_transform) {
        float4x4 local_transform_values;
        cgltf_node_transform_local(&node, &local_transform_values.rows[0].x);
        const float3x4 local_transform = float3x4{
            local_transform_values[0], local_transform_values[1], local_transform_values[2]};

        const float3x4 world_transform = parent_transform * local_transform;

        if (node.mesh) {
          const auto mesh_idx = static_cast<size_t>(node.mesh - data->meshes);
          for (const uint32 primitive_idx : primitive_indices_for_mesh[mesh_idx]) {
            model.mesh_draws.emplace_back(MeshDraw{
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
    process_node(*scene.nodes[node_idx], float3x4{math::identity3x4()});
  }

  // Only upload base color images referenced by the forward path.
  std::vector<uint32> image_indices(data->images_count, UINT32_MAX);
  enum class TextureType { BaseColor, Normal, Count };
  auto add_texture = [&image_indices, &data, &model, &parent_dir](
                         [[maybe_unused]]
                         TextureType type,
                         const cgltf_texture* texture) -> std::expected<uint32, std::string> {
    if (!texture || !texture->image || !texture->image->uri ||
        std::string_view(texture->image->uri).starts_with("data:")) {
      return std::unexpected("Invalid texture");
    }
    auto& index = image_indices[texture->image - data->images];
    if (index == UINT32_MAX) {
      index = static_cast<uint32>(model.images.size());
      model.images.emplace_back(ModelUploadData::ImageParams{
          .path = parent_dir / std::string(texture->image->uri),
      });
    }
    return index;
  };

  for (size_t i = 0; i < data->materials_count; ++i) {
    const cgltf_material& material = data->materials[i];
    auto base_color_result = add_texture(
        TextureType::BaseColor, material.pbr_metallic_roughness.base_color_texture.texture);
    if (!base_color_result) {
      return std::unexpected(std::format("Cannot load base color texture for material {}: {}", i,
                                         base_color_result.error()));
    }
    auto normal_result = add_texture(TextureType::Normal, material.normal_texture.texture);
    if (!normal_result && material.normal_texture.texture) {
      return std::unexpected(
          std::format("Cannot load normal texture for material {}: {}", i, normal_result.error()));
    }

    model.materials.push_back({.albedo_idx = base_color_result.value(),
                               .normal_idx = normal_result ? normal_result.value() : 0});
  }
  if (model.mesh_draws.empty() || model.meshlets.empty()) {
    return std::unexpected(std::format("No indexed triangles in {}", path.string()));
  }
  return model;
}

} // namespace gfx

template <>
ref_ptr<Model> load_asset<Model>(const AssetMetadata& metadata) {
  auto model_result = gfx::load_static_gltf_model(metadata.path);
  if (!model_result) {
    return nullptr;
  }

  return App::get().renderer().upload_model(model_result.value());
}
