#include "scene/Scene.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <toml++/toml.hpp>
#include <unordered_set>
#include <utility>

namespace scene {
namespace {

std::expected<std::filesystem::path, std::string>
resolve_project_file(const std::filesystem::path& project_root, const std::filesystem::path& path) {
  const auto relative_path = path.lexically_normal();
  if (relative_path.empty() || relative_path == "." || relative_path.has_root_path() ||
      *relative_path.begin() == "..") {
    return std::unexpected{
        std::format("Expected a project-relative file path, got '{}'", path.string())};
  }
  return project_root / relative_path;
}

std::expected<glm::vec3, std::string> read_position(const toml::node* node) {
  if (!node) {
    return glm::vec3{0.0f};
  }
  const auto* coordinates = node->as_array();
  if (!coordinates || coordinates->size() != 3) {
    return std::unexpected{"position must contain three coordinates"};
  }
  glm::vec3 position{};
  for (glm::length_t i = 0; i < position.length(); ++i) {
    const auto coordinate = (*coordinates)[static_cast<size_t>(i)].value<double>();
    if (!coordinate || !std::isfinite(*coordinate) ||
        std::abs(*coordinate) > std::numeric_limits<float>::max()) {
      return std::unexpected{"position coordinates must be finite numbers in float range"};
    }
    position[i] = static_cast<float>(*coordinate);
  }
  return position;
}

std::expected<Instance, std::string> read_instance(const toml::node& node,
                                                   const std::filesystem::path& project_root) {
  const auto* table = node.as_table();
  if (!table) {
    return std::unexpected{"expected an instance table"};
  }
  for (const auto& [key, value] : *table) {
    if (key != "id" && key != "model" && key != "position") {
      return std::unexpected{std::format("unknown instance key '{}'", key.str())};
    }
  }
  const auto id = (*table)["id"].value<std::string>();
  const auto model = (*table)["model"].value<std::string>();
  if (!id || id->empty() || !model || model->empty()) {
    return std::unexpected{"id and model must be nonempty strings"};
  }
  auto model_path = resolve_project_file(project_root, *model);
  if (!model_path) {
    return std::unexpected{std::move(model_path.error())};
  }
  auto position = read_position(table->get("position"));
  if (!position) {
    return std::unexpected{std::move(position.error())};
  }
  return Instance{.id = *id, .model_path = std::move(*model_path), .position = *position};
}

} // namespace

std::expected<std::vector<Instance>, std::string>
load_scene(const std::filesystem::path& project_root, const std::filesystem::path& scene_path) {
  const auto path = resolve_project_file(project_root, scene_path);
  if (!path) {
    return std::unexpected{path.error()};
  }
  try {
    const auto table = toml::parse_file(path->string());
    if (table["schema_version"].value_exact<int64_t>() != 1) {
      return std::unexpected{std::format("{}: expected schema_version = 1", path->string())};
    }
    const auto* entries = table["instances"].as_array();
    if (!entries) {
      return std::unexpected{std::format("{}: expected an instances array", path->string())};
    }

    std::vector<Instance> instances;
    std::unordered_set<std::string> ids;
    instances.reserve(entries->size());
    for (const auto& node : *entries) {
      auto instance = read_instance(node, project_root);
      const auto line = node.source().begin.line;
      if (!instance) {
        return std::unexpected{std::format("{}:{}: {}", path->string(), line, instance.error())};
      }
      if (!ids.insert(instance->id).second) {
        return std::unexpected{
            std::format("{}:{}: duplicate instance id '{}'", path->string(), line, instance->id)};
      }
      instances.push_back(std::move(*instance));
    }
    return instances;
  } catch (const toml::parse_error& error) {
    return std::unexpected{std::format("{}:{}:{}: {}", path->string(), error.source().begin.line,
                                       error.source().begin.column, error.description())};
  }
}

} // namespace scene
