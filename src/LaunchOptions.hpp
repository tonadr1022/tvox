#pragma once

#include "scene/Scene.hpp"

#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

struct LaunchOptions {
  std::optional<uint64_t> frame_limit;
  std::filesystem::path project_path;
  std::filesystem::path scene_path;
  std::filesystem::path model_path;
  std::filesystem::path shader_package;
};

[[nodiscard]]
std::expected<LaunchOptions, std::string> parse_launch_options(int argc, const char* const* argv);

[[nodiscard]]
std::expected<std::vector<scene::Instance>, std::string>
load_scene_for_launch(const LaunchOptions& options);
