#pragma once

#include "graphics/BindlessTexture.hpp"
#include "graphics/util/IndexAllocator.hpp"
#include "meshlet_shared.h"
#include "vertex_shared.h"
#include <filesystem>
#include <glm/mat4x4.hpp>
#include <vector>

namespace gfx {

namespace rhi {
class Device;
}

struct Mesh {
  uint32_t vertex_offset_idx;
  uint32_t vertex_count;
  uint32_t index_offset_idx;
  uint32_t index_count;
  uint32_t material_idx;
  uint32_t meshlet_base;
  uint32_t meshlet_count;
};

struct ModelDraw {
  uint32_t mesh_idx{};
  glm::mat4 transform{1.0f};
};

struct Material {
  uint32_t albedo_idx;
};

struct Model {
  std::vector<Vertex> vertices;
  std::vector<uint32_t> indices;
  std::vector<ModelDraw> draws;
  std::vector<Mesh> meshes;
  std::vector<MeshletGPUData> meshlets;
  std::vector<uint32_t> meshlet_vertices;
  std::vector<MeshletTriangle> meshlet_triangles;
  std::vector<Material> materials;
  std::vector<BindlessTexture> textures;
};

class UploadQueue;

Model load_model(rhi::Device& device, UploadQueue& upload_queue,
                 IndexAllocator& texture_descriptor_index_allocator,
                 const std::filesystem::path& path);

} // namespace gfx
