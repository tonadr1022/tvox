#pragma once

#include "entt/entity/fwd.hpp"

namespace gfx {
class Renderer;
}

void sync_render_instances(entt::registry& reg, gfx::Renderer& renderer);
