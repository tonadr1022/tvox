#pragma once

#include "core/Assert.hpp"
#include "core/Types.hpp"
#include <NoGraphicsAPIUtility/shader_types.h>
#include <entt/entt.hpp>
#include <filesystem>
#include <optional>
#include <string>
#include <unordered_map>

struct Model;

using RenderInstanceHandle = uint32;

namespace scene {

struct Instance {
  std::string id;
  std::filesystem::path model_path;
  float3 position{0.0f};
};

struct TransformComponent {
  float3 position;
  float4 rotation; // quat
};

struct MeshRenderComponent {
  ref_ptr<Model> model;
};

struct RenderInstanceComponent {
  RenderInstanceHandle handle;
};

struct SceneCamera {
  float3 position;
  float3 target;
};

class Scene {
public:
  std::optional<SceneCamera> camera;

  entt::registry& registry() {
    return registry_;
  }

  entt::entity create_entity() {
    return registry_.create();
  }

  template <typename Component, typename... Args>
  void add_component(entt::entity entity, Args&&... args) {
    registry_.emplace<Component>(entity, std::forward<Args>(args)...);
  }

  template <typename Component>
  Component& get_component(entt::entity entity) {
    return registry_.get<Component>(entity);
  }

private:
  entt::registry registry_;
};

// TODO: unload scenes
class SceneManager {
public:
  explicit SceneManager() = default;
  ~SceneManager();
  Scene* load_scene(const std::filesystem::path& scene_path);
  Scene* active_scene() {
    ASSERT(!scenes_.empty(), "No scene loaded");
    return scenes_.empty() ? nullptr : &scenes_.begin()->second;
  }

private:
  std::unordered_map<std::string, Scene> scenes_;
};

} // namespace scene
