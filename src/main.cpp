#include "App.hpp"
#include "core/FileIo.hpp"
#include "graphics/ShaderPackage.hpp"
#include "scene/Scene.hpp"

#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <expected>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace {
struct Options {
  std::optional<uint64_t> frame_limit;
  std::filesystem::path project_path;
  std::filesystem::path scene_path;
  std::filesystem::path model_path;
  std::filesystem::path shader_package;
};

std::expected<Options, std::string> parse_args(int argc, const char* const* argv) {
  Options options;
  std::optional<uint64_t> frame_limit;
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg{argv[i]};
    constexpr std::string_view option{"--frames"};
    std::string_view value;

    if (arg == "--project" || arg == "--scene" || arg == "--model" || arg == "--shader-package") {
      auto& path = arg == "--project" ? options.project_path
                   : arg == "--scene" ? options.scene_path
                   : arg == "--model" ? options.model_path
                                      : options.shader_package;
      ++i;
      if (i == argc || !path.empty() || !*argv[i] || std::string_view(argv[i]).starts_with("--")) {
        return std::unexpected{std::string{arg} + " requires one path"};
      }
      path = argv[i];
      continue;
    }
    if (arg == option) {
      ++i;
      if (i == argc) {
        return std::unexpected{"--frames requires a positive integer"};
      }
      value = argv[i];
    } else if (arg.starts_with("--frames=")) {
      value = arg.substr(option.size() + 1);
    } else {
      return std::unexpected{
          "usage: tvox [--project directory] [--scene path | --model path] [--frames count] "
          "[--shader-package directory]"};
    }

    uint64_t frames{};
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), frames);
    if (error != std::errc{} || end != value.data() + value.size() || frames == 0) {
      return std::unexpected{"--frames requires a positive integer"};
    }
    if (frame_limit) {
      return std::unexpected{"--frames may only be specified once"};
    }
    frame_limit = frames;
  }
  if (!options.scene_path.empty() && !options.model_path.empty()) {
    return std::unexpected{"--scene and --model are mutually exclusive"};
  }
  options.frame_limit = frame_limit;
  return options;
}

} // namespace

int main(int argc, char* argv[]) try {
  auto args = parse_args(argc, argv);
  if (!args) {
    std::cerr << args.error() << '\n';
    return 2;
  }

  const bool preview_model = !args->model_path.empty();
  std::vector<scene::Instance> instances;
  if (preview_model) {
    auto model_path = std::filesystem::absolute(args->project_path / args->model_path);
    instances.push_back({.id = "preview", .model_path = std::move(model_path)});
  } else {
    const auto project_root = args->project_path.empty()
                                  ? core::resource_path("project")
                                  : std::filesystem::absolute(args->project_path);
    const char* default_scene = args->project_path.empty() ? "scenes/cube.toml" : "scene.toml";
    const auto scene_path =
        args->scene_path.empty() ? std::filesystem::path{default_scene} : args->scene_path;
    auto loaded_scene = scene::load_scene(project_root, scene_path);
    if (!loaded_scene) {
      std::cerr << loaded_scene.error() << '\n';
      return 1;
    }
    instances = std::move(*loaded_scene);
  }

  auto shader_root = args->shader_package;
  if (shader_root.empty()) {
    const char* package = std::getenv("TVOX_SHADER_PACKAGE");
    if (package && *package) {
      shader_root = package;
    } else {
#ifdef TVOX_SOURCE_DIR
      shader_root = gfx::shader_cache_directory() / "active";
#else
      shader_root = core::resource_path("shaders");
#endif
    }
  }
  std::error_code shader_error;
  const auto generation = std::filesystem::canonical(shader_root, shader_error);
  if (shader_error ||
      !std::filesystem::is_regular_file(generation / "manifest.toml", shader_error)) {
    std::cerr << "No shader package at " << shader_root << '\n';
#ifdef TVOX_SOURCE_DIR
    std::cerr << "Run ./scripts/compile-shaders.sh to prepare the development cache.\n";
#endif
    return 1;
  }
  App app{generation};
  if (auto result = app.load_scene(instances); !result) {
    std::cerr << result.error() << '\n';
    return 1;
  }
  app.run(preview_model ? glm::vec3{0, 2, 0} : glm::vec3{0, 0.6f, 4}, args->frame_limit);
} catch (const std::exception& error) {
  std::cerr << error.what() << '\n';
  return 1;
}
