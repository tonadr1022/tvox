#pragma once

#include "scene/Scene.hpp"

#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

struct LaunchOptions {
  struct Extent {
    uint32_t width = 1920;
    uint32_t height = 1080;
  };

  std::optional<uint64_t> frame_limit;
  uint32_t hiz_max_extent = 1024;
  bool occlusion_culling = true;
  bool benchmark = false;
  bool headless = false;
  std::optional<Extent> extent;
  std::filesystem::path capture_color_path;
  std::filesystem::path capture_depth_path;
  std::filesystem::path project_path;
  std::filesystem::path scene_path;
  std::filesystem::path model_path;
};

[[nodiscard]]
std::expected<LaunchOptions, std::string> parse_launch_options(int argc, const char* const* argv);

[[nodiscard]]
std::expected<std::vector<scene::Instance>, std::string>
load_scene_for_launch(const LaunchOptions& options);
