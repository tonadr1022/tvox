#pragma once

#include "graphics/BindlessTexture.hpp"
#include "graphics/ModelLoad.hpp"
#include "graphics/rhi/Graphics.hpp"
#include "graphics/shaders/ShaderCache.hpp"
#include "graphics/util/BumpAllocator.hpp"
#include "graphics/util/IndexAllocator.hpp"
#include "graphics/util/UploadQueue.hpp"
#include "instance_data_shared.h"

#include <filesystem>
#include <memory>
#include <offsetAllocator.hpp>
#include <optional>
#include <string_view>

namespace gfx {
namespace rhi {
class Device;
}

struct ModelInstance {
  // TODO: better way to reference models
  uint32_t model_idx;
};

template <typename T>
class SubAllocatedBuffer {
public:
  SubAllocatedBuffer(rhi::Device& device, uint32_t capacity) : offset_allocator_(capacity) {
    device.create_buffer(
        rhi::BufferDesc{
            .size = static_cast<size_t>(capacity * sizeof(T)),
            .memory_type = rhi::MemoryType::GpuOnly,
        },
        buffer_);
  }

  T* gpu_ptr() {
    return reinterpret_cast<T*>(buffer_.gpu_ptr);
  }

  OffsetAllocator::Allocation allocate(UploadQueue& upload_queue, std::span<T> data) {
    size_t size_bytes = data.size_bytes();
    auto allocation = offset_allocator_.allocate(data.size());
    upload_queue.upload_to_buffer(
        buffer_, allocation.offset * sizeof(T),
        std::span<std::byte>{reinterpret_cast<std::byte*>(data.data()), data.size_bytes()});
    return allocation;
  }

private:
  OffsetAllocator::Allocator offset_allocator_;
  rhi::Buffer buffer_;
};

struct ModelGpuManager {
  OffsetAllocator::Allocator instance_data_index_allocator{1024};
  rhi::Buffer instance_data_buf;
};

class Renderer {
public:
  Renderer();
  ~Renderer();
  struct InitInfo {
    SDL_Window* window{};
    std::filesystem::path shader_root;
    std::filesystem::path cache_root;
  };

  struct CameraInfo {
    glm::vec3 position;
    glm::vec3 forward;
  };

  void init(const InitInfo& info);
  void render(const CameraInfo& camera);

private:
  void reload_shaders();
  void recreate_textures();
  /// Load a cooked metallib by logical technique id + stage (entry from registry).
  bool load_shader(rhi::Shader& shader, std::string_view technique, rhi::ShaderType stage);

  SDL_Window* window_{};
  std::optional<ShaderCache> shader_cache_;
  std::unique_ptr<gfx::rhi::Device> device_;
  gfx::rhi::Swapchain swapchain_;

  UploadQueue upload_queue_;
  rhi::TimelinePoint latest_completion_sema_;
  rhi::Shader basic_vs_;
  rhi::Shader basic_fs_;
  rhi::Shader basic_cs_;
  rhi::Shader post_process_vs_;
  rhi::Shader post_process_fs_;
  rhi::Pipeline basic_;
  rhi::Pipeline post_process_;
  rhi::Pipeline basic_comp_pso_;
  size_t frame_num_{};
  size_t frames_in_flight_{2};

  BindlessTexture color_att_tex_;
  BindlessTexture depth_att_tex_;
  rhi::Buffer frame_scratch_buffers_[2];
  std::optional<BumpAllocator> frame_allocators_[2];
  rhi::Buffer test_gpu_allocation_buffer_;
  rhi::CmdPool cmd_pools_[rhi::k_max_frames_in_flight];
  IndexAllocator texture_descriptor_index_allocator_;
  std::vector<Model> models_;
  std::vector<ModelInstance> instances_;

  std::optional<SubAllocatedBuffer<Vertex>> all_vertices_buf_;
  std::optional<SubAllocatedBuffer<InstanceGPUData>> instance_data_buf_;
  std::optional<SubAllocatedBuffer<MeshGPUData>> mesh_data_buf_;
  std::optional<SubAllocatedBuffer<MaterialGPUData>> material_data_buf_;
};
} // namespace gfx
