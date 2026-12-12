#pragma once
#include "Scene.hpp"
#include "Textures.hpp"
#include "debug/DebugUI.hpp"
#include <SDL3/SDL_metal.h>
#include <array>

namespace gfx {
class Renderer {
public:
  Renderer() = default;
  ~Renderer();
  struct InitInfo {
    SDL_Window* window{};
    std::filesystem::path scene;
    bool enable_mesh_shaders{};
  };

  struct CameraInfo {
    glm::vec3 position;
    glm::vec3 forward;
  };

  void init(const InitInfo& info);
  bool render(const CameraInfo& camera);

  void process_debug_ui_event(const SDL_Event& event) {
    debug_ui_.process_event(event);
  }

  bool debug_ui_wants_mouse() const {
    return debug_ui_.wants_mouse();
  }

  bool debug_ui_wants_keyboard() const {
    return debug_ui_.wants_keyboard();
  }

  void shutdown();

private:
  struct Frame {
    gpu::CommandPool* pool{};
    gpu::GpuHeap scratch{};
    gpu::TimelinePoint completion{};
  };
  void create_pipelines();
  void resize(gpu::CommandBuffer* commands, gpu::uint32x2 extent);
  void release_targets();

  SDL_MetalView view_{};
  gpu::Device* device_{};
  DebugUI debug_ui_;
  std::array<Frame, 2> frames_{};
  size_t frame_index_{};
  gpu::TimelinePoint latest_{};
  Scene scene_;
  SampledTextures sampled_;
  TextureSet targets_;
  gpu::uint32x2 extent_{};
  gpu::RenderView* color_{};
  gpu::RenderView* depth_{};
  gpu::PSO* forward_{};
  gpu::PSO* post_{};
  gpu::PSO* ui_{};
  bool use_mesh_{};
};
} // namespace gfx
