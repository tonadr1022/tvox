#pragma once

#include "core/Types.hpp"
#include "graphics/Renderer.hpp"
#include "platform/Window.hpp"
#include "scene/Scene.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>

class App {
public:
  explicit App(const std::filesystem::path& shader_root);
  ~App();
  [[nodiscard]]
  std::expected<void, std::string> load_scene(std::span<const scene::Instance> instances);
  void run(glm::vec3 position, std::optional<uint64_t> max_frames);

private:
  gpu::Device* device_;
  // TODO: cross platform ts
  SDL_MetalView view_;
  Window window_;
  gfx::ImGuiUI imgui_ui_;
  scoped_ptr<gfx::Renderer> renderer_;
};
