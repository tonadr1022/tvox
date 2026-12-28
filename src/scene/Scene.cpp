#include "scene/Scene.hpp"
#include "App.hpp"
#include "Asset.hpp"
#include "core/Logger.hpp"
#include "yaml-cpp/yaml.h"
#include <array>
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

using ComponentLoadFn = std::function<void(entt::registry&, entt::entity, const YAML::Node&)>;

std::unordered_map<std::string, ComponentLoadFn>& get_component_loaders() {
  static std::unordered_map<std::string, ComponentLoadFn> loaders = {
      {"Transform",
       [](entt::registry& reg, entt::entity entity, const YAML::Node& node) {
         auto position = node["position"].as<std::array<float, 3>>();
         Transform transform{.position = {position[0], position[1], position[2]}};
         if (node["scale"]) {
           transform.scale = node["scale"].as<float>();
         }
         if (node["rotation"]) {
           const auto q = node["rotation"].as<std::array<float, 4>>();
           const quaternion orientation{q[0], q[1], q[2], q[3]};
           if (!(math::dot(orientation, orientation) > 0.0f)) {
             throw YAML::BadConversion(node["rotation"].Mark());
           }
           transform.orientation = math::normalize(orientation);
         }
         reg.emplace<TransformComponent>(entity, transform);
       }},
      {"Model", [](entt::registry& reg, entt::entity entity, const YAML::Node& node) {
         auto guid = node["guid"].as<Guid>();
         reg.emplace<MeshRenderComponent>(
             entity, App::get().assets().get_asset<Model>(AssetReference::from_guid(guid)));
       }}};
  return loaders;
}

} // namespace

SceneManager::~SceneManager() = default;

Scene* SceneManager::load_scene(const std::filesystem::path& scene_path) {
  ASSERT(!scenes_.contains(scene_path.string()));
  FATAL_IF(!scenes_.empty(), "Only one scene can be loaded at a time for now");

  Scene scene{};
  LINFO("Loading scene from {}", scene_path.string());
  try {
    YAML::Node root_node = YAML::LoadFile(scene_path.string());
    FATAL_IF(root_node["schemaVersion"].as<int>() != 1, "Unsupported scene schema version");

    if (const auto camera = root_node["camera"]) {
      const auto position = camera["position"].as<std::array<float, 3>>();
      const auto target = camera["target"].as<std::array<float, 3>>();
      scene.camera = SceneCamera{.position = {position[0], position[1], position[2]},
                                 .target = {target[0], target[1], target[2]}};
    }

    for (YAML::Node entity_node : root_node["entities"]) {
      auto entity = scene.create_entity();
      const auto& component_loaders = get_component_loaders();
      for (YAML::Node component : entity_node["components"]) {
        const auto& type = component["type"].as<std::string>();
        auto loader_it = component_loaders.find(type);
        if (loader_it == component_loaders.end()) {
          LERROR("Unknown component type '{}' in scene {}", type, scene_path.string());
          continue;
        }
        loader_it->second(scene.registry(), entity, component);
      }
    }
  } catch (const YAML::Exception& e) {
    LERROR("Failed to load scene {}: {}", scene_path.string(), e.what());
    return nullptr;
  }

  return &scenes_.emplace(scene_path.string(), std::move(scene)).first->second;
}

} // namespace scene
