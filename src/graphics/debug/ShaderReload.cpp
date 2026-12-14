#include "ShaderReload.hpp"

#include "SDL3/SDL_error.h"
#include "core/Logger.hpp"
#include "graphics/Renderer.hpp"
#include "graphics/ShaderPackage.hpp"
#include <utility>

namespace gfx {

ShaderReload::ShaderReload() : cache_directory_(development_shader_cache()) {
}

void ShaderReload::request() {
  if (cook_) {
    return;
  }
  const auto output = cache_directory_.string();
  const char* args[] = {TVOX_SOURCE_DIR "/scripts/compile-shaders.sh", "--output", output.c_str(),
                        nullptr};
  cook_.reset(SDL_CreateProcess(args, false));
  if (cook_) {
    LINFO("Cooking changed shaders");
  } else {
    LERROR("Cannot start the shader cooker: {}", SDL_GetError());
  }
}

void ShaderReload::update(Renderer& renderer) {
  int status{};
  if (!cook_ || !SDL_WaitProcess(cook_.get(), false, &status)) {
    return;
  }
  cook_.reset();
  if (status != 0) {
    LERROR("Shader cook failed (status {}). Keeping the current shaders", status);
    return;
  }
  auto shaders = ShaderPackage::open(cache_directory_ / "active");
  if (!shaders) {
    LERROR("Cannot reload shaders: {}. Keeping the current shaders", shaders.error());
    return;
  }
  renderer.reload_graphics_pipelines(std::move(*shaders));
}

} // namespace gfx
