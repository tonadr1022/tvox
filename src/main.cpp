#include "App.hpp"

#include <charconv>
#include <cstdint>
#include <expected>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>

namespace {
struct Options {
  std::optional<uint64_t> frame_limit;
  bool mesh_shaders_enabled{true};
  std::filesystem::path scene;
};

std::expected<Options, std::string> parse_args(int argc, char** argv) {
  Options options;
  std::optional<uint64_t> frame_limit;
  bool mesh_shader_option_seen{};
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg{argv[i]};
    constexpr std::string_view option{"--frames"};
    std::string_view value;

    if (arg == "--scene") {
      if (++i == argc || !options.scene.empty() || !*argv[i]) {
        return std::unexpected{"--scene requires one glTF path"};
      }
      options.scene = argv[i];
      continue;
    }
    if (arg == option) {
      if (++i == argc) {
        return std::unexpected{"--frames requires a positive integer"};
      }
      value = argv[i];
    } else if (arg.starts_with("--frames=")) {
      value = arg.substr(option.size() + 1);
    } else if (arg == "--mesh-shaders" || arg == "--mesh-shaders=on") {
      if (mesh_shader_option_seen) {
        return std::unexpected{"--mesh-shaders may only be specified once"};
      }
      options.mesh_shaders_enabled = true;
      mesh_shader_option_seen = true;
      continue;
    } else if (arg == "--no-mesh-shaders" || arg == "--mesh-shaders=off") {
      if (mesh_shader_option_seen) {
        return std::unexpected{"--mesh-shaders may only be specified once"};
      }
      options.mesh_shaders_enabled = false;
      mesh_shader_option_seen = true;
      continue;
    } else {
      return std::unexpected{
          "usage: tvox [--scene path] [--frames count] [--mesh-shaders[=on|off]]"};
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
  options.frame_limit = frame_limit;
  return options;
}
} // namespace

int main(int argc, char** argv) {
  auto args = parse_args(argc, argv);
  if (!args) {
    std::cerr << args.error() << '\n';
    return 2;
  }

  App app{args->mesh_shaders_enabled, args->scene};
  app.run(args->frame_limit);
}
