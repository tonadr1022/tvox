#include "depth_reduce_shared.h"
#include "NoGraphicsAPI/shader.slang"

GPU_ROOT(DepthReducePassRoot, g_root)

[shader("compute")]
[numthreads(DEPTH_REDUCE_GROUP_SIZE_X, DEPTH_REDUCE_GROUP_SIZE_Y, 1)]
void cs_main(uint2 coord: SV_DispatchThreadID) {
  if (any(coord >= g_root.destination_extent)) {
    return;
  }

  RWTexture2D<float> output_texture =
      gpu_texture<RWTexture2D<float>>(g_root.output_tex_id);
  Texture2D<float> source_texture = gpu_texture<Texture2D<float>>(g_root.input_tex_id);

  if (all(g_root.source_extent == g_root.destination_extent)) {
    output_texture[coord] = source_texture.Load(int3(coord, 0));
    return;
  }

  if (all(g_root.source_extent == 2u * g_root.destination_extent)) {
    float2 uv = (float2(coord) + 0.5f) / float2(g_root.destination_extent);
    float4 depths = source_texture.Gather(gpu_sampler(SAMPLER_NEAREST_CLAMP), uv);
    output_texture[coord] = max(max(depths.x, depths.y), max(depths.z, depths.w));
    return;
  }

  // An odd source dimension can make the footprint three texels wide or tall.
  uint2 begin = coord * g_root.source_extent / g_root.destination_extent;
  uint2 end = ((coord + 1u) * g_root.source_extent + g_root.destination_extent - 1u) /
              g_root.destination_extent;

  float depth = 0.0f;
  for (uint y = begin.y; y < end.y; ++y) {
    for (uint x = begin.x; x < end.x; ++x) {
      depth = max(depth, source_texture.Load(int3(x, y, 0)));
    }
  }
  output_texture[coord] = depth;
}
