#include "build_hiz_pyramid_shared.h"
#include "NoGraphicsAPI/shader.slang"
#include "math.slang"

GPU_ROOT(BuildHiZPyramidRoot, g_root)

groupshared float s_depth[HIZ_REDUCTION_GROUP_WIDTH * HIZ_REDUCTION_GROUP_WIDTH];

// Sample the destination center in source UVs. Mip 0 spans at most two source pixels
// per axis, so the gather covers their centers. Later batches reduce exact 2x2 blocks.
float gather_max_depth(Texture2D<float> source_texture, uint2 dst_coord) {
  const float2 uv = (float2(dst_coord) + 0.5f) * g_root.inverse_first_mip_extent;
  return max_quad(source_texture.Gather(gpu_sampler(SAMPLER_NEAREST_CLAMP), uv));
}

void store_mip(uint mip_offset, uint2 coord, float depth) {
  // Guard against non-square pyramids where one axis hits 1 before the other.
  const uint2 mip_extent = max(g_root.first_mip_extent >> mip_offset, 1u);
  if (all(coord < mip_extent)) {
    WTexture2D<float> output_texture =
        gpu_texture<WTexture2D<float>>(g_root.output_mip_texture_indices[mip_offset]);
    output_texture.Store(coord, depth);
  }
}

// Reduces up to 6 mip levels per dispatch:
//   - Each 16x16 group (256 threads) covers a 32x32 tile of batch mip 0.
//   - Mip 0 -> Mip 1 happens purely in registers (4 gathers per thread -> 1 reduced value).
//   - Mips 2..5 reduce 16x16 -> 8x8 -> 4x4 -> 2x2 -> 1x1 in groupshared memory.
[shader("compute")]
[numthreads(HIZ_REDUCTION_GROUP_WIDTH * HIZ_REDUCTION_GROUP_WIDTH, 1, 1)]
void cs_build_hiz_pyramid(uint2 group_id: SV_GroupID, uint tid: SV_GroupIndex) {
  const uint2 local_pos = swizzle_16x16(tid);
  const uint2 mip1_pos = group_id * HIZ_REDUCTION_GROUP_WIDTH + local_pos;
  const uint2 mip0_base = mip1_pos * 2u;

  Texture2D<float> source_texture = gpu_texture<Texture2D<float>>(g_root.source_depth_texture_index);

  const float d00 = gather_max_depth(source_texture, mip0_base + uint2(0u, 0u));
  const float d10 = gather_max_depth(source_texture, mip0_base + uint2(1u, 0u));
  const float d01 = gather_max_depth(source_texture, mip0_base + uint2(0u, 1u));
  const float d11 = gather_max_depth(source_texture, mip0_base + uint2(1u, 1u));

  WTexture2D<float> mip0_tex = gpu_texture<WTexture2D<float>>(g_root.output_mip_texture_indices[0]);
  if (all(mip0_base + uint2(0u, 0u) < g_root.first_mip_extent)) {
    mip0_tex.Store(mip0_base + uint2(0u, 0u), d00);
  }
  if (all(mip0_base + uint2(1u, 0u) < g_root.first_mip_extent)) {
    mip0_tex.Store(mip0_base + uint2(1u, 0u), d10);
  }
  if (all(mip0_base + uint2(0u, 1u) < g_root.first_mip_extent)) {
    mip0_tex.Store(mip0_base + uint2(0u, 1u), d01);
  }
  if (all(mip0_base + uint2(1u, 1u) < g_root.first_mip_extent)) {
    mip0_tex.Store(mip0_base + uint2(1u, 1u), d11);
  }

  if (g_root.mip_count <= 1u) {
    return;
  }

  float depth = max_quad(float4(d00, d10, d01, d11));
  store_mip(1u, mip1_pos, depth);

  if (g_root.mip_count <= 2u) {
    return;
  }

  s_depth[tid] = depth;

  uint2 pos = mip1_pos;
  [unroll]
  for (uint mip = 2u; mip < HIZ_MIPS_PER_DISPATCH; ++mip) {
    if (mip >= g_root.mip_count) {
      break;
    }
    GroupMemoryBarrierWithGroupSync();
    const uint bank_size = 256u >> (2u * (mip - 1u));
    if (tid < bank_size) {
      const float a = s_depth[tid + bank_size];
      const float b = s_depth[tid + 2u * bank_size];
      const float c = s_depth[tid + 3u * bank_size];
      depth = max_quad(float4(depth, a, b, c));
      pos >>= 1u;
      store_mip(mip, pos, depth);
      s_depth[tid] = depth;
    }
  }
}
