#pragma once

#include <NoGraphicsAPIUtility/shader_types.h>
#include <expected>
#include <filesystem>
#include <string>
#include <vector>

namespace scene {

struct Instance {
  std::string id;
  std::filesystem::path model_path;
  float3 position{0.0f};
};

[[nodiscard]]
std::expected<std::vector<Instance>, std::string>
load_scene(const std::filesystem::path& project_root, const std::filesystem::path& scene_path);

} // namespace scene
