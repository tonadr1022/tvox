#include "LaunchOptions.hpp"

#include "core/FileIo.hpp"

#include <charconv>
#include <string_view>
#include <system_error>

std::expected<LaunchOptions, std::string> parse_launch_options(int argc, const char* const* argv) {
  LaunchOptions options;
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
    if (options.frame_limit) {
      return std::unexpected{"--frames may only be specified once"};
    }
    options.frame_limit = frames;
  }
  if (!options.scene_path.empty() && !options.model_path.empty()) {
    return std::unexpected{"--scene and --model are mutually exclusive"};
  }
  return options;
}

std::expected<std::vector<scene::Instance>, std::string>
load_scene_for_launch(const LaunchOptions& options) {
  if (!options.model_path.empty()) {
    return std::vector<scene::Instance>{
        {.id = "preview",
         .model_path = std::filesystem::absolute(options.project_path / options.model_path)}};
  }

  const auto project_root = options.project_path.empty()
                                ? core::resource_path("project")
                                : std::filesystem::absolute(options.project_path);
  const char* default_scene = options.project_path.empty() ? "scenes/cube.toml" : "scene.toml";
  const auto scene_path =
      options.scene_path.empty() ? std::filesystem::path{default_scene} : options.scene_path;
  return scene::load_scene(project_root, scene_path);
}
