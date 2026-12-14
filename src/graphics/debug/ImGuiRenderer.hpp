#pragma once
#include <NoGraphicsAPIUtility/bump_allocator.hpp>

namespace gfx {
void draw_imgui(gpu::CommandBuffer* commands, const gpu::PSO* pipeline, gpu::BumpAllocator& scratch,
                gpu::uint32x2 extent);
} // namespace gfx
