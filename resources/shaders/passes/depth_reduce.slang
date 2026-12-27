#include "depth_reduce_shared.h"
#include "NoGraphicsAPI/shader.slang"

GPU_ROOT(DepthReducePassRoot, g_root)

groupshared float s_depth[DEPTH_REDUCE_GROUP_SIZE * DEPTH_REDUCE_GROUP_SIZE];

float max_quad(float4 depths) {
  return max(max(depths.x, depths.y), max(depths.z, depths.w));
}

// Bank-coherent 2x2 recursive reduction layout for a 16x16 tile (256 threads).
//
// Each LDS reduction step shrinks active threads by 4x (bank = 64, 16, 4, 1) and combines
// {tid, tid + bank, tid + 2*bank, tid + 3*bank}. Adding k*bank flips two specific bits of the
// 8-bit thread index `idx = b7 b6 b5 b4 b3 b2 b1 b0`, so we map those bit-pairs from high to low
// onto the low-to-high bits of (y, x):
//   step 0 (bank = 64, bits b7:b6) -> (y0, x0)   [2x2 quad of mip-1 texels]
//   step 1 (bank = 16, bits b5:b4) -> (y1, x1)   [2x2 quad of mip-2 texels]
//   step 2 (bank =  4, bits b3:b2) -> (y2, x2)   [2x2 quad of mip-3 texels]
//   step 3 (bank =  1, bits b1:b0) -> (y3, x3)   [final 2x2 quad -> 1x1 mip-5 texel]
//
// Because each active thread (tid < bank) keeps its own value in a register and only reads
// s_depth[tid + {1,2,3}*bank], no thread reads s_depth[0..bank-1] during the step—so writing
// s_depth[tid] back in-place has no read/write hazard and needs only one barrier per step.
uint2 swizzle_16x16(uint idx) {
  const uint x = ((idx >> 6) & 1u) | ((idx >> 3) & 2u) | (idx & 4u) | ((idx << 3) & 8u);
  const uint y = ((idx >> 7) & 1u) | ((idx >> 4) & 2u) | ((idx >> 1) & 4u) | ((idx << 2) & 8u);
  return uint2(x, y);
}

// Sample the 2x2 source quad feeding dst_coord and return its conservative max (farthest) depth.
// (2*coord + 1) sits on the exact boundary between source texels (2x, 2y)..(2x+1, 2y+1), so one
// Gather fetches all four. Clamping to max_source_uv = (source_active - 1) / source_extent keeps
// boundary tiles from sampling unwritten POT padding while still including the last valid edge
// texel (repeating edge depth under max is conservative).
float gather_max_depth(Texture2D<float> source_texture, uint2 dst_coord) {
  const float2 uv =
      min((2.0f * float2(dst_coord) + 1.0f) * g_root.inv_source_extent, g_root.max_source_uv);
  return max_quad(source_texture.Gather(gpu_sampler(SAMPLER_NEAREST_CLAMP), uv));
}

void store_mip(uint mip_offset, uint2 coord, float depth) {
  // Guard against non-square pyramids where one axis hits 1 before the other.
  const uint2 mip_extent = max(g_root.dst_extent >> mip_offset, 1u);
  if (all(coord < mip_extent)) {
    WTexture2D<float> output_texture =
        gpu_texture<WTexture2D<float>>(g_root.output_tex_ids[mip_offset]);
    output_texture.Store(coord, depth);
  }
}

// Reduces up to 6 mip levels per dispatch:
//   - Each 16x16 group (256 threads) covers a 32x32 tile of batch mip 0 (64x64 source texels).
//   - Mip 0 -> Mip 1 happens purely in registers (4 gathers per thread -> 1 reduced value).
//   - Mips 2..5 reduce 16x16 -> 8x8 -> 4x4 -> 2x2 -> 1x1 in groupshared memory.
[shader("compute")]
[numthreads(DEPTH_REDUCE_GROUP_SIZE * DEPTH_REDUCE_GROUP_SIZE, 1, 1)]
void cs_main(uint2 group_id: SV_GroupID, uint tid: SV_GroupIndex) {
  const uint2 local_pos = swizzle_16x16(tid);
  const uint2 mip1_pos = group_id * DEPTH_REDUCE_GROUP_SIZE + local_pos;
  const uint2 mip0_base = mip1_pos * 2u;

  Texture2D<float> source_texture = gpu_texture<Texture2D<float>>(g_root.input_tex_id);

  const float d00 = gather_max_depth(source_texture, mip0_base + uint2(0u, 0u));
  const float d10 = gather_max_depth(source_texture, mip0_base + uint2(1u, 0u));
  const float d01 = gather_max_depth(source_texture, mip0_base + uint2(0u, 1u));
  const float d11 = gather_max_depth(source_texture, mip0_base + uint2(1u, 1u));

  WTexture2D<float> mip0_tex = gpu_texture<WTexture2D<float>>(g_root.output_tex_ids[0]);
  if (all(mip0_base + uint2(0u, 0u) < g_root.dst_extent)) {
    mip0_tex.Store(mip0_base + uint2(0u, 0u), d00);
  }
  if (all(mip0_base + uint2(1u, 0u) < g_root.dst_extent)) {
    mip0_tex.Store(mip0_base + uint2(1u, 0u), d10);
  }
  if (all(mip0_base + uint2(0u, 1u) < g_root.dst_extent)) {
    mip0_tex.Store(mip0_base + uint2(0u, 1u), d01);
  }
  if (all(mip0_base + uint2(1u, 1u) < g_root.dst_extent)) {
    mip0_tex.Store(mip0_base + uint2(1u, 1u), d11);
  }

  if (g_root.mip_count <= 1u) {
    return;
  }

  float depth = max(max(d00, d10), max(d01, d11));
  store_mip(1u, mip1_pos, depth);

  if (g_root.mip_count <= 2u) {
    return;
  }

  s_depth[tid] = depth;

  uint2 pos = mip1_pos;
  [unroll]
  for (uint mip = 2u; mip < DEPTH_REDUCE_MAX_MIPS; ++mip) {
    if (mip >= g_root.mip_count) {
      break;
    }
    GroupMemoryBarrierWithGroupSync();
    const uint bank_size = 256u >> (2u * (mip - 1u));
    if (tid < bank_size) {
      const float a = s_depth[tid + bank_size];
      const float b = s_depth[tid + 2u * bank_size];
      const float c = s_depth[tid + 3u * bank_size];
      depth = max(max(depth, a), max(b, c));
      pos >>= 1u;
      store_mip(mip, pos, depth);
      s_depth[tid] = depth;
    }
  }
}
