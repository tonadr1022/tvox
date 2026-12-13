#pragma once
#include "NoGraphicsAPI/types.h"
#include "StaticModel.hpp"
#include "TextureHeap.hpp"
#include "debug/ImGuiUI.hpp"
#include <NoGraphicsAPIUtility/bump_allocator.hpp>
#include <SDL3/SDL_metal.h>
#include <array>
#include <glm/mat4x4.hpp>
#include <optional>

namespace gfx {
struct ImportedModel;

class Renderer {
public:
  struct InitInfo {
    SDL_Window* window{};
    gpu::Device* device{};
  };

  explicit Renderer(const InitInfo& info);

  Renderer(const Renderer&) = delete;
  Renderer& operator=(const Renderer&) = delete;
  Renderer(Renderer&&) = delete;
  Renderer& operator=(Renderer&&) = delete;

  ~Renderer();

  struct CameraInfo {
    glm::vec3 position;
    glm::vec3 forward;
  };

  void load_model(const std::filesystem::path& path);
  // returns true if frame rendered, false if no drawable available (e.g. minimized window)
  bool render_frame(const CameraInfo& camera);

  void process_imgui_event(const SDL_Event& event) {
    imgui_ui_.process_event(event);
  }

  bool imgui_wants_mouse() const {
    return imgui_ui_.wants_mouse();
  }

  bool imgui_wants_keyboard() const {
    return imgui_ui_.wants_keyboard();
  }

private:
  struct Frame {
    gpu::CommandPool* pool{};
    gpu::GpuHeap scratch{};
    gpu::TimelinePoint completion{};

    uint64 timestamps[2]{};
  };

  struct DrawItem {
    uint32 first_index;
    uint32 index_count;
  };

  struct ResidentModel {
    gpu::GpuHeap geometry{};
    gpu::GpuRange indices{};
    std::vector<DrawItem> draws;
    std::vector<Texture> images;
    StaticModel data{};
  };

  void upload_static_model(gpu::UploadQueue& uploads, const ImportedModel& model);
  void draw_static_model(gpu::CommandBuffer* commands, gpu::BumpAllocator& scratch,
                         const glm::mat4& view_projection) const;
  void create_graphics_pipelines();
  std::expected<void, std::string> resize_render_target_textures(gpu::CommandBuffer* commands,
                                                                 gpu::uint32x2 extent);
  void present(gpu::CommandBuffer* commands, Frame& frame);

  gpu::Device* device_{};
  ImGuiUI imgui_ui_;
  std::array<Frame, 2> frames_{};
  size_t frame_index_{};
  gpu::TimelinePoint latest_timeline_pt_{};
  TextureStore textures_;
  std::optional<gpu::DeleteQueue> delete_queue_;
  ResidentModel resident_model_;
  Texture imgui_font_atlas_;
  Texture scene_color_;
  Texture scene_depth_;
  gpu::SamplerDescriptorHeap* samplers_{};
  gpu::uint32x2 extent_{};
  gpu::RenderView* color_{};
  gpu::RenderView* depth_{};

  enum class Pipeline : size_t { Forward, PostProcess, ImGui, Count };

  std::array<gpu::PSO*, static_cast<size_t>(Pipeline::Count)> pipelines_{};

  gpu::PSO* get_pipeline(Pipeline id) const {
    return pipelines_[static_cast<size_t>(id)];
  }
};
} // namespace gfx
