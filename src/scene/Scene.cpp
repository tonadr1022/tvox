#include "scene/Scene.hpp"
#include "App.hpp"
#include "Asset.hpp"
#include "core/Logger.hpp"
#include "graphics/Renderer.hpp"
#include "yaml-cpp/yaml.h"
#include <cstddef>
#include <format>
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

} // namespace

SceneManager::~SceneManager() = default;

Scene* SceneManager::load_scene(const std::filesystem::path& scene_path) {
  ASSERT(!scenes_.contains(scene_path.string()));

  Scene scene{};
  LINFO("Loading scene from {}", scene_path.string());
  try {
    YAML::Node root_node = YAML::LoadFile(scene_path.string());
    FATAL_IF(root_node["schemaVersion"].as<int>() != 1, "Unsupported scene schema version");

    for (YAML::Node entity_node : root_node["entities"]) {
      Entity entity{};
      for (YAML::Node component : entity_node["components"]) {
        auto type = component["type"].as<std::string>();
        if (type == "Transform") {
          // TODO: no allocation
          auto position = component["position"].as<std::array<float, 3>>();
          entity.position = float3{position[0], position[1], position[2]};
        } else if (type == "Model") {
          auto guid = component["guid"].as<Guid>();
          entity.model = App::get().assets().get_asset<Model>(AssetReference::from_guid(guid));
          ASSERT(entity.model);
        }
      }
      scene.entities.push_back(std::move(entity));
    }
  } catch (const YAML::Exception& e) {
    LERROR("Failed to load scene {}: {}", scene_path.string(), e.what());
    return nullptr;
  }

  for (const auto& entity : scene.entities) {
    App::get().renderer().add_model_instance(entity.model, entity.position);
  }

  LINFO("loaded {} entities for scene {}", scene.entities.size(), scene_path.string());
  scenes_.emplace(scene_path.string(), std::move(scene));
  return nullptr;
}

} // namespace scene
