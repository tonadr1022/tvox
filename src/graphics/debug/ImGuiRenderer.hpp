#pragma once
#include "graphics/Textures.hpp"
#include <NoGraphicsAPIUtility/bump_allocator.hpp>

namespace gfx {
Image imgui_atlas();
void render_imgui(gpu::CommandBuffer* commands, gpu::PSO* pipeline, gpu::BumpAllocator& scratch,
                  gpu::uint32x2 extent);
} // namespace gfx
