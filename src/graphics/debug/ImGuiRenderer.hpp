#pragma once

#include "graphics/BindlessTexture.hpp"
#include "graphics/rhi/Graphics.hpp"
#include "graphics/util/BumpAllocator.hpp"
#include "graphics/util/IndexAllocator.hpp"
#include "graphics/util/UploadQueue.hpp"
#include "imgui_shared.h"
#include <imgui.h>

#include <array>
#include <vector>

namespace gfx {

namespace rhi {
class CmdEncoder;
class Device;
} // namespace rhi

class ImGuiRenderer {
public:
  ImGuiRenderer() = default;
  ~ImGuiRenderer();

  ImGuiRenderer(const ImGuiRenderer&) = delete;
  ImGuiRenderer& operator=(const ImGuiRenderer&) = delete;

  void init(rhi::Device& device, UploadQueue& upload_queue,
            IndexAllocator& texture_descriptor_index_allocator);
  void render(rhi::CmdEncoder& encoder, rhi::Pipeline& pipeline, BumpAllocator& frame_allocator,
              size_t frame_index, uint32_t framebuffer_width, uint32_t framebuffer_height);

private:
  struct DrawCommand {
    uint32_t first_index{};
    uint32_t index_count{};
    uint32_t texture_index{};
    ImVec4 clip_rect{};
  };

  void ensure_buffer(rhi::Buffer& buffer, size_t required_size);

  rhi::Device* device_{};
  BindlessTexture font_texture_;
  std::array<rhi::Buffer, rhi::k_max_frames_in_flight> vertex_buffers_;
  std::array<rhi::Buffer, rhi::k_max_frames_in_flight> index_buffers_;
  std::array<std::vector<ImGuiGPUVertex>, rhi::k_max_frames_in_flight> cpu_vertices_;
  std::array<std::vector<uint32_t>, rhi::k_max_frames_in_flight> cpu_indices_;
  std::array<std::vector<DrawCommand>, rhi::k_max_frames_in_flight> draw_commands_;
};

} // namespace gfx
