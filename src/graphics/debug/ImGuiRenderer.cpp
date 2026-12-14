#include "ImGuiRenderer.hpp"
#include "NoGraphicsAPI/NoGraphicsAPI.hpp"
#include "NoGraphicsAPI/types.h"
#include "NoGraphicsAPIUtility/bump_allocator.hpp"
#include "core/Assert.hpp"
#include "graphics/Renderer.hpp"
#include "imgui_shared.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <imgui.h>

namespace gfx {
std::expected<void, std::string> Renderer::update_imgui_textures() {
  const auto* draw_data = ImGui::GetDrawData();
  if (!draw_data || !draw_data->Textures) {
    return {};
  }

  for (auto* data : *draw_data->Textures) {
    if (data->Status == ImTextureStatus_WantDestroy && data->UnusedFrames > 0) {
      if (auto entry = imgui_textures_.find(data); entry != imgui_textures_.end()) {
        textures_.retire(std::move(entry->second), latest_timeline_pt_.value);
        imgui_textures_.erase(entry);
      }
      data->SetTexID(ImTextureID_Invalid);
      data->SetStatus(ImTextureStatus_Destroyed);
      continue;
    }
    if (data->Status != ImTextureStatus_WantCreate && data->Status != ImTextureStatus_WantUpdates) {
      continue;
    }
    if (data->Format != ImTextureFormat_RGBA32) {
      return std::unexpected("Unsupported ImGui texture format");
    }
    if (auto slots = textures_.reserve_sampled_slots(1, latest_timeline_pt_.value); !slots) {
      return slots;
    }

    gpu::UploadQueue queue{device_};
    if (!queue.valid()) {
      return std::unexpected("Cannot create ImGui upload queue");
    }
    // Upload a replacement so earlier frames can keep sampling the old atlas.
    TextureUploadBatch batch{textures_, queue};
    auto replacement = batch.upload(
        {.extent = {static_cast<uint32>(data->Width), static_cast<uint32>(data->Height)},
         .format = gpu::Format::rgba8_unorm,
         .pixels = {data->GetPixels(), static_cast<size_t>(data->GetSizeInBytes())}});
    if (!replacement) {
      return std::unexpected(std::move(replacement.error()));
    }
    batch.wait();

    auto& texture = imgui_textures_[data];
    if (texture.native()) {
      textures_.retire(std::move(texture), latest_timeline_pt_.value);
    }
    texture = std::move(*replacement);
    data->SetTexID(static_cast<ImTextureID>(texture.sampled_index().value()) + 1);
    data->SetStatus(ImTextureStatus_OK);
  }
  return {};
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
