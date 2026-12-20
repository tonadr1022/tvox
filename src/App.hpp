#pragma once

#include "NoGraphicsAPIUtility/shader_types.h"
#include "core/Types.hpp"
#include "graphics/debug/ImGuiUI.hpp"
#include "scene/Scene.hpp"

#include <SDL3/SDL_metal.h>
#include <chrono>
#include <cstdint>
#include <expected>
#include <span>
#include <string>

namespace gfx {
class Renderer;
} // namespace gfx

namespace gpu {
struct Device;
} // namespace gpu

class App {
public:
  App(float3 position, std::optional<size_t> max_frames, SDL_Window* window);
  ~App();
  [[nodiscard]]
  std::expected<void, std::string> load_scene(std::span<const scene::Instance> instances);
  SDL_AppResult process_event(SDL_Event& event);
  SDL_AppResult process_frame();
  void on_imgui() const;
  void shutdown();

private:
  gpu::Device* device_{};
  // TODO: cross platform ts
  SDL_Window* window_{};
  SDL_MetalView view_{};
  gfx::ImGuiUI imgui_ui_;
  scoped_ptr<gfx::Renderer> renderer_;
  bool mouse_look_{};
  uint8_t mouse_look_button_{};
  float yaw_{-90.f};
  float pitch_{-8.f};
  size_t rendered_frames_{};
  float3 position_{};
  std::chrono::time_point<std::chrono::steady_clock> previous_frame_ =
      std::chrono::steady_clock::now();
  std::optional<size_t> max_frames_;
};
