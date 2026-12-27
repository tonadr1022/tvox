#pragma once

#include "Asset.hpp"
#include "NoGraphicsAPIUtility/shader_types.h"
#include "core/Assert.hpp"
#include "core/Types.hpp"
#include "graphics/debug/ImGuiUI.hpp"
#include "scene/Scene.hpp"

#include <SDL3/SDL_metal.h>
#include <chrono>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <string>

namespace gfx {
class Renderer;
} // namespace gfx

namespace scene {
class SceneManager;
}

namespace gpu {
struct Device;
} // namespace gpu

class App : private NonCopyable {
public:
  struct InitInfo {
    float3 position;
    std::optional<size_t> max_frames;
    uint32 hiz_max_extent;
    bool occlusion_culling;
    bool benchmark;
    std::optional<uint2> headless_extent;
    std::filesystem::path capture_color_path;
    std::filesystem::path capture_depth_path;
    SDL_Window* window;
  };

  static App& get() {
    ASSERT(instance, "App instance not initialized");
    return *instance;
  }
  static void init(const InitInfo& info);
  static void shutdown();

  AssetManager& assets() {
    return *asset_mgr_;
  }

  gfx::Renderer& renderer() {
    return *renderer_;
  }

  [[nodiscard]]
  std::expected<void, std::string> load_scene(const std::filesystem::path& path);
  SDL_AppResult process_event(SDL_Event& event);
  SDL_AppResult process_frame();
  void on_imgui() const;

  explicit App(const InitInfo& info);

private:
  static scoped_ptr<App> instance;
  void shutdown_impl();

  gpu::Device* device_{};
  // TODO: cross platform ts
  SDL_Window* window_{};
  SDL_MetalView view_{};
  gfx::ImGuiUI imgui_ui_;

  scoped_ptr<AssetManager> asset_mgr_;
  scoped_ptr<gfx::Renderer> renderer_;
  scoped_ptr<scene::SceneManager> scene_mgr_;

  bool benchmark_{};
  bool mouse_look_{};
  uint8_t mouse_look_button_{};
  float yaw_{180.f};
  float pitch_{};
  size_t rendered_frames_{};
  float3 position_{};
  std::chrono::time_point<std::chrono::steady_clock> previous_frame_ =
      std::chrono::steady_clock::now();
  std::optional<size_t> max_frames_;
  std::filesystem::path capture_color_path_;
  std::filesystem::path capture_depth_path_;
};
