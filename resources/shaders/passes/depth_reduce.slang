#include "depth_reduce_shared.h"
#include "NoGraphicsAPI/shader.slang"

GPU_ROOT(DepthReducePassRoot, g_root)

float max_quad(float4 depths) {
  return max(max(depths.x, depths.y), max(depths.z, depths.w));
}

[shader("compute")]
[numthreads(DEPTH_REDUCE_GROUP_SIZE_X, DEPTH_REDUCE_GROUP_SIZE_Y, 1)]
void cs_main(uint2 coord: SV_DispatchThreadID) {
  if (any(coord >= g_root.destination_extent)) {
    return;
  }
  Texture2D<float> source_texture = gpu_texture<Texture2D<float>>(g_root.input_tex_id);
  float2 uv = (2.0f * float2(coord) + 1.0f) * g_root.inv_source_extent;
  float depth = max_quad(source_texture.Gather(gpu_sampler(SAMPLER_NEAREST_CLAMP), uv));
  WTexture2D<float> output_texture = gpu_texture<WTexture2D<float>>(g_root.output_tex_id);
  output_texture.Store(coord, depth);
}
