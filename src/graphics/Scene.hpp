#pragma once
#include "ModelLoad.hpp"
#include "meshlet_pass_shared.h"
#include <NoGraphicsAPIUtility/bump_allocator.hpp>
#include <NoGraphicsAPIUtility/upload_queue.hpp>

namespace gfx {
struct Scene {
  struct DrawItem {
    uint32 first_index;
    uint32 index_count;
  };
  std::vector<DrawItem> draws;
  gpu::GpuHeap geometry{};
  Vertex* vertices{};
  gpu::GpuRange indices{};
  InstanceGPUData* instances{};
  MeshGPUData* meshes{};
  MaterialGPUData* materials{};
  MeshletGPUData* meshlets{};
  uint32* meshlet_vertices{};
  MeshletTriangle* meshlet_triangles{};
  MeshletCandidate* candidates{};
  uint32 candidate_count{};

  void upload(gpu::Device* device, gpu::UploadQueue& uploads, const Model& model,
              uint32 first_image);
  void draw(gpu::CommandBuffer* commands, gpu::BumpAllocator& scratch,
            const glm::mat4& view_projection, bool use_mesh) const;
};
} // namespace gfx
