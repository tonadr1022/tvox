#pragma once

#include "Asset.hpp"
#include "NoGraphicsAPIUtility/math.hpp"
#include "core/Types.hpp"
#include "meshlet_shared.h"
#include "vertex_shared.h"
#include <expected>
#include <filesystem>
#include <string>
#include <vector>

namespace gfx {

struct Mesh {
  uint32 vertex_offset_idx;
  uint32 vertex_count;
  uint32 index_offset_idx;
  uint32 index_count;
  uint32 material_idx;
  uint32 meshlet_base;
  uint32 meshlet_count;
};

struct MeshDraw {
  uint32 mesh_idx{};
  float3x4 transform{math::identity3x4()};
};

struct Material {
  uint32 albedo_idx;
  uint32 normal_idx;
};

/*
need to separate the concept of intermediate load data and the final representation of a model.
- intermediate: geometry, image cpu data
- persistent: transforms, draw cmds

ModelRef = load_model(path)

load_model(path) {
  load gltf data.
  this function passes things straight to the renderer, which does the upload
}

  */
struct ModelUploadData {
  std::vector<Vertex> vertices;
  std::vector<uint32> indices;
  std::vector<MeshDraw> mesh_draws;
  std::vector<Mesh> meshes;
  std::vector<MeshletGPUData> meshlets;
  std::vector<uint32> meshlet_vertices;
  std::vector<MeshletTriangle> meshlet_triangles;
  std::vector<Material> materials;

  struct ImageParams {
    std::filesystem::path path;
  };

  std::vector<ImageParams> images;
};

std::expected<ModelUploadData, std::string>
load_static_gltf_model(const std::filesystem::path& path);

} // namespace gfx

struct Model {
  uint32 gpu_model_handle; // TODO: abstract this/use a better handle concept for renderer. maybe
                           // entt component?
  std::vector<gfx::MeshDraw> mesh_draws;
};

template <>
ref_ptr<Model> load_asset<Model>(const AssetMetadata& metadata);
