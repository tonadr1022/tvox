#pragma once

#include "core/Types.hpp"
#include "graphics/Renderer.hpp"
#include "platform/Window.hpp"

#include <cstdint>
#include <optional>

class App {
public:
  explicit App(const std::filesystem::path& model_path);
  ~App();
  std::expected<void, std::string> init(bool mesh_shaders_enabled,
                                        const std::filesystem::path& model_path);
  void run(std::optional<uint64_t> max_frames = std::nullopt);

private:
  gpu::Device* device_;
  // TODO: cross platform ts
  SDL_MetalView view_;
  Window window_;
  scoped_ptr<gfx::Renderer> renderer_;
  bool use_default_cube_{};
};
