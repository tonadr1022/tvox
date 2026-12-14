#pragma once

#include "SDL3/SDL_process.h"
#include "core/Types.hpp"

#include <filesystem>

namespace gfx {

class Renderer;

class ShaderReload {
public:
  ShaderReload();

  void request();
  void update(Renderer& renderer);

private:
  std::filesystem::path cache_directory_;
  scoped_ptr<SDL_Process, decltype(&SDL_DestroyProcess)> cook_{nullptr, SDL_DestroyProcess};
};

} // namespace gfx
