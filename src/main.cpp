#include "App.hpp"
#include "LaunchOptions.hpp"
#include "graphics/ShaderPackage.hpp"

#include <exception>
#include <iostream>

int main(int argc, char* argv[]) try {
  const auto options = parse_launch_options(argc, argv);
  if (!options) {
    std::cerr << options.error() << '\n';
    return 2;
  }

  const auto scene = load_scene_for_launch(*options);
  if (!scene) {
    std::cerr << scene.error() << '\n';
    return 1;
  }
  const auto shaders = gfx::ShaderPackage::open_for_launch(options->shader_package);
  if (!shaders) {
    std::cerr << shaders.error() << '\n';
    return 1;
  }

  App app{*shaders};
  if (const auto result = app.load_scene(*scene); !result) {
    std::cerr << result.error() << '\n';
    return 1;
  }

  const auto camera_position =
      options->model_path.empty() ? glm::vec3{0, 0.6f, 4} : glm::vec3{0, 2, 0};
  app.run(camera_position, options->frame_limit);
} catch (const std::exception& error) {
  std::cerr << error.what() << '\n';
  return 1;
}
