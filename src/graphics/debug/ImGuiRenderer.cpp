#include "ImGuiRenderer.hpp"
#include "NoGraphicsAPI/NoGraphicsAPI.hpp"
#include "NoGraphicsAPI/types.h"
#include "NoGraphicsAPIUtility/bump_allocator.hpp"
#include "core/Assert.hpp"
#include "graphics/TextureHeap.hpp"
#include "imgui_shared.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <imgui.h>

namespace gfx {
ImageView get_or_create_imgui_font_atlas() {
  unsigned char* pixels{};
  int width{}, height{};
  auto* fonts = ImGui::GetIO().Fonts;
  fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
  FATAL_IF(!pixels || width <= 0 || height <= 0, "Empty font atlas");
  return {.extent = {static_cast<uint32>(width), static_cast<uint32>(height)},
          .format = gpu::Format::rgba8_unorm,
          .pixels = {pixels, static_cast<size_t>(width) * static_cast<size_t>(height) * 4}};
}

void set_imgui_font_atlas_binding(uint32 binding) {
  ImGui::GetIO().Fonts->SetTexID(static_cast<ImTextureID>(binding) + 1);
}

void draw_imgui(gpu::CommandBuffer* commands, const gpu::PSO* pipeline, gpu::BumpAllocator& scratch,
                gpu::uint32x2 extent) {
  static_assert(sizeof(ImDrawVert) == sizeof(ImGuiGPUVertex));
  static_assert(offsetof(ImDrawVert, pos) == offsetof(ImGuiGPUVertex, position));
  static_assert(offsetof(ImDrawVert, uv) == offsetof(ImGuiGPUVertex, uv));
  static_assert(offsetof(ImDrawVert, col) == offsetof(ImGuiGPUVertex, color));
  const auto* data = ImGui::GetDrawData();
  if (!data || !data->TotalVtxCount) {
    return;
  }
  const auto origin = data->DisplayPos;
  const auto scale = data->FramebufferScale;
  const auto width = static_cast<float>(extent.x), height = static_cast<float>(extent.y);
  gpu::bind_pso(commands, pipeline);
  for (const auto* list : data->CmdLists) {
    if (list->IdxBuffer.empty()) {
      continue;
    }
    const auto vertices = scratch.allocate<ImGuiGPUVertex>(list->VtxBuffer.Size);
    const auto indices = scratch.allocate<ImDrawIdx>(list->IdxBuffer.Size);
    FATAL_IF(!vertices.cpu || !indices.cpu, "ImGui geometry exceeds frame scratch");
    std::memcpy(vertices.cpu, list->VtxBuffer.Data, list->VtxBuffer.size_in_bytes());
    std::memcpy(indices.cpu, list->IdxBuffer.Data, list->IdxBuffer.size_in_bytes());
    for (const auto& cmd : list->CmdBuffer) {
      // ImGui inserts callbacks in place of draws. ResetRenderState is a sentinel.
      if (cmd.UserCallback) {
        if (cmd.UserCallback == ImDrawCallback_ResetRenderState) {
          gpu::bind_pso(commands, pipeline);
        } else {
          cmd.UserCallback(list, &cmd);
        }
        continue;
      }
      const auto clip = cmd.ClipRect;
      const float x = std::floor(std::clamp((clip.x - origin.x) * scale.x, 0.f, width));
      const float y = std::floor(std::clamp((clip.y - origin.y) * scale.y, 0.f, height));
      const float right = std::ceil(std::clamp((clip.z - origin.x) * scale.x, 0.f, width));
      const float bottom = std::ceil(std::clamp((clip.w - origin.y) * scale.y, 0.f, height));
      const auto texture_id = cmd.GetTexID();
      if (right <= x || bottom <= y || !cmd.ElemCount || !texture_id) {
        continue;
      }
      gpu::set_scissor(commands, {static_cast<int32>(x), static_cast<int32>(y),
                                  static_cast<uint32>(right - x), static_cast<uint32>(bottom - y)});
      const auto root = scratch.allocate_root<ImGuiRoot>();
      FATAL_IF(!root.cpu, "ImGui roots exceed frame scratch");
      *root.cpu = {.vertices = vertices.gpu,
                   .display_pos = {origin.x, origin.y},
                   .framebuffer_scale = {scale.x, scale.y},
                   .framebuffer_size = {width, height},
                   .texture_idx = static_cast<uint32>(texture_id - 1)};
      gpu::draw_indexed(commands, root.gpu, gpu::gpu_range(indices),
                        sizeof(ImDrawIdx) == 2 ? gpu::IndexType::uint16 : gpu::IndexType::uint32,
                        cmd.ElemCount, 1, cmd.IdxOffset, static_cast<int32>(cmd.VtxOffset));
    }
  }
}
} // namespace gfx
