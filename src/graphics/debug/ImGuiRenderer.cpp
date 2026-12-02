#include "ImGuiRenderer.hpp"

#include "core/Assert.hpp"
#include "graphics/rhi/CmdEncoder.hpp"
#include "graphics/rhi/Device.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <imgui.h>

namespace gfx {

ImGuiRenderer::~ImGuiRenderer() {
  if (!device_) {
    return;
  }
  for (rhi::Buffer& buffer : vertex_buffers_) {
    if (buffer.internal_data) {
      device_->destroy_buffer(buffer);
    }
  }
  for (rhi::Buffer& buffer : index_buffers_) {
    if (buffer.internal_data) {
      device_->destroy_buffer(buffer);
    }
  }
  if (font_texture_.internal_data) {
    device_->destroy_texture(font_texture_);
  }
}

void ImGuiRenderer::init(rhi::Device& device, UploadQueue& upload_queue,
                         IndexAllocator& texture_descriptor_index_allocator) {
  device_ = &device;

  unsigned char* pixels{};
  int width{};
  int height{};
  ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
  FATAL_IF(width <= 0 || height <= 0 || !pixels, "ImGui font atlas is empty");

  FATAL_IF(!device_->create_texture(font_texture_, {.width = static_cast<uint32_t>(width),
                                                    .height = static_cast<uint32_t>(height),
                                                    .depth = 1,
                                                    .format = rhi::Format::Rgba8Unorm,
                                                    .usage = rhi::TextureUsage::ShaderRead}),
           "Failed to create ImGui font texture");
  font_texture_.index = texture_descriptor_index_allocator.alloc();
  device_->write_texture_desc({.texture_type = rhi::TextureType::D2}, font_texture_,
                              font_texture_.index);
  upload_queue.upload_to_texture(
      font_texture_,
      {
          .src_size = {static_cast<uint32_t>(width), static_cast<uint32_t>(height), 1},
          .data = pixels,
          .bytes_per_row = static_cast<uint32_t>(width * 4),
      });
  ImGui::GetIO().BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset;
  ImGui::GetIO().Fonts->SetTexID(static_cast<ImTextureID>(font_texture_.index));
}

void ImGuiRenderer::ensure_buffer(rhi::Buffer& buffer, size_t required_size) {
  if (buffer.internal_data && buffer.desc.size >= required_size) {
    return;
  }
  if (buffer.internal_data) {
    device_->destroy_buffer(buffer);
  }
  const size_t capacity = std::bit_ceil(std::max<size_t>(required_size, 64ull * 1024));
  FATAL_IF(!device_->create_buffer({.size = capacity, .memory_type = rhi::MemoryType::CpuVisible},
                                   buffer),
           "Failed to create ImGui frame buffer");
}

void ImGuiRenderer::render(rhi::CmdEncoder& encoder, rhi::Pipeline& pipeline,
                           BumpAllocator& frame_allocator, size_t frame_index,
                           uint32_t framebuffer_width, uint32_t framebuffer_height) {
  ImDrawData* draw_data = ImGui::GetDrawData();
  if (!draw_data || draw_data->TotalVtxCount == 0 || framebuffer_width == 0 ||
      framebuffer_height == 0) {
    return;
  }

  ASSERT(frame_index < rhi::k_max_frames_in_flight);
  auto& vertices = cpu_vertices_[frame_index];
  auto& indices = cpu_indices_[frame_index];
  auto& commands = draw_commands_[frame_index];
  vertices.clear();
  indices.clear();
  commands.clear();
  vertices.reserve(static_cast<size_t>(draw_data->TotalVtxCount));
  indices.reserve(static_cast<size_t>(draw_data->TotalIdxCount));

  for (const ImDrawList* draw_list : draw_data->CmdLists) {
    const auto vertex_base = static_cast<uint32_t>(vertices.size());
    for (const ImDrawVert& vertex : draw_list->VtxBuffer) {
      vertices.emplace_back(ImGuiGPUVertex{
          .position = {vertex.pos.x, vertex.pos.y},
          .uv = {vertex.uv.x, vertex.uv.y},
          .color = vertex.col,
      });
    }

    for (const ImDrawCmd& draw_command : draw_list->CmdBuffer) {
      if (draw_command.UserCallback || draw_command.ElemCount == 0) {
        continue;
      }
      const auto first_index = static_cast<uint32_t>(indices.size());
      for (uint32_t index_offset = 0; index_offset < draw_command.ElemCount; ++index_offset) {
        indices.emplace_back(vertex_base + draw_command.VtxOffset +
                             draw_list->IdxBuffer[draw_command.IdxOffset + index_offset]);
      }
      const ImTextureID texture_id = draw_command.GetTexID();
      commands.emplace_back(DrawCommand{
          .first_index = first_index,
          .index_count = draw_command.ElemCount,
          .texture_index =
              texture_id == 0 ? font_texture_.index : static_cast<uint32_t>(texture_id),
          .clip_rect = draw_command.ClipRect,
      });
    }
  }

  if (vertices.empty() || indices.empty()) {
    return;
  }
  ensure_buffer(vertex_buffers_[frame_index], vertices.size() * sizeof(ImGuiGPUVertex));
  ensure_buffer(index_buffers_[frame_index], indices.size() * sizeof(uint32_t));
  std::memcpy(vertex_buffers_[frame_index].cpu_ptr, vertices.data(),
              vertices.size() * sizeof(ImGuiGPUVertex));
  std::memcpy(index_buffers_[frame_index].cpu_ptr, indices.data(),
              indices.size() * sizeof(uint32_t));

  encoder.bind_pipeline(pipeline);
  encoder.set_depth_stencil_state({
      .depth_test_enabled = false,
      .depth_write_enabled = false,
      .depth_compare = rhi::CompareOp::Always,
  });

  const ImVec2 clip_offset = draw_data->DisplayPos;
  const ImVec2 clip_scale = {1, 1};
  for (const DrawCommand& command : commands) {
    const float min_x = std::clamp((command.clip_rect.x - clip_offset.x) * clip_scale.x, 0.0f,
                                   static_cast<float>(framebuffer_width));
    const float min_y = std::clamp((command.clip_rect.y - clip_offset.y) * clip_scale.y, 0.0f,
                                   static_cast<float>(framebuffer_height));
    const float max_x = std::clamp((command.clip_rect.z - clip_offset.x) * clip_scale.x, 0.0f,
                                   static_cast<float>(framebuffer_width));
    const float max_y = std::clamp((command.clip_rect.w - clip_offset.y) * clip_scale.y, 0.0f,
                                   static_cast<float>(framebuffer_height));
    if (max_x <= min_x || max_y <= min_y) {
      continue;
    }
    encoder.set_scissor(
        {static_cast<uint32_t>(min_x), static_cast<uint32_t>(min_y)},
        {static_cast<uint32_t>(max_x - min_x), static_cast<uint32_t>(max_y - min_y)});

    auto root = frame_allocator.allocate<ImGuiRoot>(1);
    *root.cpu = ImGuiRoot{
        .vertices = reinterpret_cast<ImGuiGPUVertex*>(vertex_buffers_[frame_index].gpu_ptr),
        .display_pos = {draw_data->DisplayPos.x, draw_data->DisplayPos.y},
        .framebuffer_scale = {1, 1},
        .framebuffer_size =
            {
                static_cast<float>(framebuffer_width),
                static_cast<float>(framebuffer_height),
            },
        .texture_idx = command.texture_index,
    };
    encoder.draw_indexed(root.gpu, command.index_count, command.first_index,
                         index_buffers_[frame_index]);
  }
}

} // namespace gfx
