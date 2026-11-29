#pragma once

#include "graphics/BindlessTexture.hpp"
#include "graphics/util/IndexAllocator.hpp"
#include "vertex_shared.h"
#include <filesystem>
#include <glm/gtc/quaternion.hpp>
#include <glm/vec3.hpp>
#include <vector>

namespace gfx {

namespace rhi {
class Device;
}

constexpr uint32_t k_invalid_index = UINT32_MAX;

struct Mesh {
  uint32_t vertex_offset_idx;
  uint32_t vertex_count;
  uint32_t index_offset_idx;
  uint32_t index_count;
  uint32_t material_idx;
};

// TODO:
struct Node {
  glm::vec3 position;
  float scale;
  glm::quat orientation;
  uint32_t child_node_start_idx;
  uint32_t child_node_count;
  uint32_t mesh_idx{k_invalid_index};
};

struct Material {
  uint32_t albedo_idx;
};

struct Model {
  std::vector<Vertex> vertices;
  std::vector<uint32_t> indices;
  std::vector<Node> nodes;
  std::vector<Mesh> meshes;
  std::vector<Material> materials;
  std::vector<BindlessTexture> textures;
  rhi::Buffer vert_buf;
  rhi::Buffer index_buf;
};

class UploadQueue;

Model load_model(rhi::Device& device, UploadQueue& upload_queue,
                 IndexAllocator& texture_descriptor_index_allocator,
                 const std::filesystem::path& path);

} // namespace gfx
