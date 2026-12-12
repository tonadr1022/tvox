#pragma once

#include "graphics/Renderer.hpp"
#include "platform/Window.hpp"

#include <cstdint>
#include <optional>

class App {
public:
  ~App();
  std::expected<void, std::string> init(bool mesh_shaders_enabled,
                                        const std::filesystem::path& model_path);
  void run(std::optional<uint64_t> max_frames = std::nullopt);

private:
  Window window_;
  gfx::Renderer renderer_;
  bool use_default_cube_{};
};
