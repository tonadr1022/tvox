#pragma once

#include <expected>
#include <filesystem>
#include <glm/vec3.hpp>
#include <string>
#include <vector>

namespace scene {

struct Instance {
  std::string id;
  std::filesystem::path model_path;
  glm::vec3 position{0.0f};
};

[[nodiscard]]
std::expected<std::vector<Instance>, std::string>
load_scene(const std::filesystem::path& project_root, const std::filesystem::path& scene_path);

} // namespace scene
