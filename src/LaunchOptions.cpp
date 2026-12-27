#include "LaunchOptions.hpp"

#include "core/Assert.hpp"

#include "core/FileIo.hpp"

#include <bit>
#include <charconv>
#include <string_view>
#include <system_error>

std::expected<LaunchOptions, std::string> parse_launch_options(int argc, const char* const* argv) {
  LaunchOptions options;
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg{argv[i]};
    constexpr std::string_view option{"--frames"};
    std::string_view value;

    if (arg == "--benchmark") {
      options.benchmark = true;
      continue;
    }
    if (arg == "--headless") {
      options.headless = true;
      continue;
    }
    if (arg == "--extent") {
      if (++i == argc) {
        return std::unexpected{"--extent requires WxH (e.g. 1920x1080)"};
      }
      const std::string_view spec{argv[i]};
      const size_t sep = spec.find('x');
      if (sep == std::string_view::npos || sep == 0 || sep + 1 == spec.size()) {
        return std::unexpected{"--extent requires WxH (e.g. 1920x1080)"};
      }
      uint32_t width{};
      uint32_t height{};
      const auto w_res = std::from_chars(spec.data(), spec.data() + sep, width);
      const auto h_res = std::from_chars(spec.data() + sep + 1, spec.data() + spec.size(), height);
      if (w_res.ec != std::errc{} || w_res.ptr != spec.data() + sep || h_res.ec != std::errc{} ||
          h_res.ptr != spec.data() + spec.size() || width == 0 || height == 0 || width > 16384 ||
          height > 16384) {
        return std::unexpected{"--extent requires WxH with positive dimensions up to 16384"};
      }
      options.extent = LaunchOptions::Extent{.width = width, .height = height};
      continue;
    }
    if (arg == "--no-hiz") {
      options.occlusion_culling = false;
      continue;
    }
    if (arg == "--hiz-size") {
      if (++i == argc) {
        return std::unexpected{"--hiz-size requires a power of two up to 4096"};
      }
      const std::string_view size{argv[i]};
      uint32_t extent{};
      const auto [end, error] = std::from_chars(size.data(), size.data() + size.size(), extent);
      if (error != std::errc{} || end != size.end() || !std::has_single_bit(extent) ||
          extent > 4096) {
        return std::unexpected{"--hiz-size requires a power of two up to 4096"};
      }
      options.hiz_max_extent = extent;
      continue;
    }

    if (arg == "--project" || arg == "--scene" || arg == "--model" || arg == "--capture-color" ||
        arg == "--capture-depth") {
      auto& path = arg == "--project"         ? options.project_path
                   : arg == "--scene"         ? options.scene_path
                   : arg == "--model"         ? options.model_path
                   : arg == "--capture-color" ? options.capture_color_path
                                              : options.capture_depth_path;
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
      return std::unexpected{"usage: tvox [--project directory] [--scene path | --model path] "
                             "[--frames count] [--hiz-size extent] [--no-hiz] [--benchmark] "
                             "[--headless [--extent WxH]] [--capture-color path] "
                             "[--capture-depth path]"};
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
  if (options.extent && !options.headless) {
    return std::unexpected{"--extent requires --headless"};
  }
  if (options.headless && !options.frame_limit) {
    return std::unexpected{"--headless requires --frames"};
  }
  if ((!options.capture_color_path.empty() || !options.capture_depth_path.empty()) &&
      !options.frame_limit) {
    return std::unexpected{"Capturing scene attachments requires --frames"};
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
  FATAL_IF(true, "lol");
}
