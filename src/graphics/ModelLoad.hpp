#pragma once

#include "meshlet_shared.h"
#include "vertex_shared.h"
#include <expected>
#include <filesystem>
#include <glm/mat4x4.hpp>
#include <string>
#include <vector>

namespace gfx {

struct Mesh {
  uint32_t vertex_offset_idx;
  uint32_t vertex_count;
  uint32_t index_offset_idx;
  uint32_t index_count;
  uint32_t material_idx;
  uint32_t meshlet_base;
  uint32_t meshlet_count;
};

struct MeshDraw {
  uint32_t mesh_idx{};
  glm::mat4 transform{1.0f};
};

struct Material {
  uint32_t albedo_idx;
  uint32_t normal_idx;
};

struct ImportedModel {
  std::vector<Vertex> vertices;
  std::vector<uint32_t> indices;
  std::vector<MeshDraw> mesh_draws;
  std::vector<Mesh> meshes;
  std::vector<MeshletGPUData> meshlets;
  std::vector<uint32_t> meshlet_vertices;
  std::vector<MeshletTriangle> meshlet_triangles;
  std::vector<Material> materials;

  struct ImageParams {
    std::filesystem::path path;
  };

  std::vector<ImageParams> images;
};

std::expected<ImportedModel, std::string> load_static_gltf_model(const std::filesystem::path& path);

} // namespace gfx
