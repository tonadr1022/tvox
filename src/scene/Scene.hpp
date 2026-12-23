#pragma once

#include "Asset.hpp"
#include <NoGraphicsAPIUtility/shader_types.h>
#include <expected>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

struct Model;

namespace scene {

struct Instance {
  std::string id;
  std::filesystem::path model_path;
  float3 position{0.0f};
};

// TODO: ECS
struct Entity {
  float3 position;
  ref_ptr<Model> model;
};

class Scene {
public:
  std::vector<Entity> entities;
};

// TODO: unload scenes
class SceneManager {
public:
  explicit SceneManager() = default;
  ~SceneManager();
  Scene* load_scene(const std::filesystem::path& scene_path);

private:
  std::unordered_map<std::string, Scene> scenes_;
};

} // namespace scene
