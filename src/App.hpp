#pragma once

#include "core/Types.hpp"
#include "graphics/debug/ImGuiUI.hpp"
#include "platform/Window.hpp"
#include "scene/Scene.hpp"

#include <SDL3/SDL_metal.h>
#include <cstdint>
#include <expected>
#include <glm/ext/vector_float3.hpp>
#include <optional>
#include <span>
#include <string>

namespace gfx {
class Renderer;
class ShaderPackage;
} // namespace gfx

namespace gpu {
struct Device;
} // namespace gpu

class App {
public:
  explicit App(const gfx::ShaderPackage& shaders);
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
