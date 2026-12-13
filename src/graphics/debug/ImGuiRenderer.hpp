#pragma once
#include "graphics/TextureHeap.hpp"
#include <NoGraphicsAPIUtility/bump_allocator.hpp>

namespace gfx {
ImageView get_or_create_imgui_font_atlas();
void set_imgui_font_atlas_binding(uint32 binding);
void draw_imgui(gpu::CommandBuffer* commands, const gpu::PSO* pipeline, gpu::BumpAllocator& scratch,
                gpu::uint32x2 extent);
} // namespace gfx
