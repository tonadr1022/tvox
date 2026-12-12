#pragma once
#include "graphics/TextureHeap.hpp"
#include <NoGraphicsAPIUtility/bump_allocator.hpp>

namespace gfx {
Image get_or_create_imgui_font_atlas();
void draw_imgui(gpu::CommandBuffer* commands, const gpu::PSO* pipeline, gpu::BumpAllocator& scratch,
                gpu::uint32x2 extent);
} // namespace gfx
