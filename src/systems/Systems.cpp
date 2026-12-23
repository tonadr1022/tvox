#include "Systems.hpp"
#include "graphics/Renderer.hpp"
#include "scene/Scene.hpp"

#include <entt/entity/registry.hpp>

void sync_render_instances(entt::registry& reg, gfx::Renderer& renderer) {
  auto view = reg.view<scene::MeshRenderComponent, scene::TransformComponent>(
      entt::exclude<scene::RenderInstanceComponent>);

  for (auto [e, mesh, transform] : view.each()) {
    auto handle = renderer.add_model_instance(mesh.model, transform.position);
    reg.emplace<scene::RenderInstanceComponent>(e,
                                                scene::RenderInstanceComponent{.handle = handle});
  }
}
