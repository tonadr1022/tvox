#include "depth_reduce_shared.h"
#include "NoGraphicsAPI/shader.slang"

GPU_ROOT(DepthReducePassRoot, g_root)

float max_quad(float4 depths) {
  return max(max(depths.x, depths.y), max(depths.z, depths.w));
}

float gather_depth(uint2 coord) {
  Texture2D<float> source_texture = gpu_texture<Texture2D<float>>(g_root.input_tex_id);
  // Center the gather on a fixed 2x2 block. Clamp handles axes that have reached one texel.
  float2 uv = (2.0f * float2(coord) + 1.0f) * g_root.inv_source_extent;
  return max_quad(source_texture.Gather(gpu_sampler(SAMPLER_NEAREST_CLAMP), uv));
}

void store_depth(uint index, uint2 coord, float depth) {
  WTexture2D<float> output_texture = gpu_texture<WTexture2D<float>>(index);
  output_texture.Store(coord, depth);
}

[shader("compute")]
[numthreads(DEPTH_REDUCE_GROUP_SIZE_X, DEPTH_REDUCE_GROUP_SIZE_Y, 1)]
void cs_main(uint2 coord: SV_DispatchThreadID) {
  if (any(coord >= g_root.destination_extent)) {
    return;
  }
  store_depth(g_root.output_tex_ids.x, coord, gather_depth(coord));
}

float resample_depth(uint2 coord) {
  Texture2D<float> source_texture = gpu_texture<Texture2D<float>>(g_root.input_tex_id);
  // Round the footprint outwards to include every overlapping source texel.
  uint2 shift = uint2(firstbithigh(g_root.destination_extent));
  uint2 first = (coord * g_root.source_extent) >> shift;
  uint2 end = ((coord + 1u) * g_root.source_extent + g_root.destination_extent - 1u) >> shift;
  float depth = 0.0f;
  if (any(end - first == 1u)) {
    for (uint y = first.y; y < end.y; ++y) {
      for (uint x = first.x; x < end.x; ++x) {
        depth = max(depth, source_texture.Load(int3(x, y, 0)));
      }
    }
    return depth;
  }

  SamplerState sampler = gpu_sampler(SAMPLER_NEAREST_CLAMP);
  // Overlap the last gather on odd-width footprints so all taps stay inside.
  for (uint y = first.y; y < end.y; y += 2u) {
    for (uint x = first.x; x < end.x; x += 2u) {
      uint2 corner = min(uint2(x, y), end - 2u);
      float2 uv = (float2(corner) + 1.0f) * g_root.inv_source_extent;
      depth = max(depth, max_quad(source_texture.Gather(sampler, uv)));
      // Far-plane depth is already the conservative maximum for standard Z.
      if (depth == 1.0f) {
        return depth;
      }
    }
  }
  return depth;
}

[shader("compute")]
[numthreads(DEPTH_REDUCE_GROUP_SIZE_X, DEPTH_REDUCE_GROUP_SIZE_Y, 1)]
void cs_resample(uint2 coord: SV_DispatchThreadID) {
  if (any(coord >= g_root.destination_extent)) {
    return;
  }
  store_depth(g_root.output_tex_ids.x, coord, resample_depth(coord));
}

// Each reduction writes a separate region so no lane overwrites another lane's input.
groupshared float tile[64 + 16 + 4];

float reduce_tile(uint index, uint stride) {
  return max_quad(float4(tile[index], tile[index + 1u],
                         tile[index + stride], tile[index + stride + 1u]));
}

// Only used when the whole 8x8 group fits in the first destination mip.
[shader("compute")]
[numthreads(DEPTH_REDUCE_GROUP_SIZE_X, DEPTH_REDUCE_GROUP_SIZE_Y, 1)]
void cs_batch(uint2 coord: SV_DispatchThreadID, uint2 group: SV_GroupID,
              uint lane: SV_GroupIndex) {
  float depth = gather_depth(coord);
  store_depth(g_root.output_tex_ids.x, coord, depth);
  tile[lane] = depth;
  GroupMemoryBarrierWithGroupSync();

  if (lane < 16u) {
    uint2 local = uint2(lane % 4u, lane / 4u);
    float reduced = reduce_tile(local.y * 16u + local.x * 2u, 8u);
    store_depth(g_root.output_tex_ids.y, group * 4u + local, reduced);
    tile[64u + lane] = reduced;
  }
  GroupMemoryBarrierWithGroupSync();

  if (lane < 4u) {
    uint2 local = uint2(lane % 2u, lane / 2u);
    float reduced = reduce_tile(64u + local.y * 8u + local.x * 2u, 4u);
    store_depth(g_root.output_tex_ids.z, group * 2u + local, reduced);
    tile[80u + lane] = reduced;
  }
  GroupMemoryBarrierWithGroupSync();

  if (lane == 0u) {
    store_depth(g_root.output_tex_ids.w, group, reduce_tile(80u, 2u));
  }
}
