#pragma once

#include "instance_data_shared.h"

float3 rotate_direction(float4 orientation, float3 direction) {
  const float3 t = 2.0f * cross(orientation.xyz, direction);
  return direction + orientation.w * t + cross(orientation.xyz, t);
}

float3 transform_point(InstanceGPUData instance, float3 point) {
  return instance.position + instance.scale * rotate_direction(instance.orientation, point);
}

float4 transform_sphere(InstanceGPUData instance, float4 sphere) {
  const float3 center = transform_point(instance, sphere.xyz);
  return float4(center, sphere.w * abs(instance.scale));
}

// Frustum planes have unit inward-pointing normals (dot(n, p) + d >= 0 is inside).
// The sphere is completely outside a plane iff its center's signed distance is < -radius.
bool is_sphere_in_frustum(float4 sphere, float4 planes[6]) {
  for (uint i = 0; i < 6; ++i) {
    const float4 plane = planes[i];
    if (dot(plane.xyz, sphere.xyz) + plane.w < -sphere.w) {
      return false;
    }
  }
  return true;
}

bool is_cone_backfacing(float4 sphere, float3 camera_position, float3 axis, float cutoff) {
  const float3 to_center = sphere.xyz - camera_position;
  return dot(to_center, axis) >= cutoff * length(to_center) + sphere.w;
}

struct ProjectedSphere {
  float2 uv_min;
  float2 uv_max;
  float min_depth;
};

// 2D Polyhedral Bounds of a Clipped, Perspective-Projected 3D Sphere. Michael Mara, Morgan McGuire.
// 2013
bool project_sphere(float4 sphere, float4x4 view, float4 perspective, float near_plane,
                    out ProjectedSphere projected) {
  projected = {};
  const float3 view_center = mul(view, float4(sphere.xyz, 1.0)).xyz;
  const float view_depth = -view_center.z;
  const float radius = sphere.w + 0.0001f;
  const float near_depth = view_depth - radius;
  if (near_depth <= near_plane) {
    return false;
  }

  const float denom = (view_depth - radius) * (view_depth + radius);
  const float2 spread = radius * sqrt(view_center.xy * view_center.xy + denom);
  const float2 scale = perspective.xy * (0.5f / denom);
  const float2 uv_a = (view_center.xy * view_depth - spread) * scale + 0.5f;
  const float2 uv_b = (view_center.xy * view_depth + spread) * scale + 0.5f;
  projected.uv_min = saturate(min(uv_a, uv_b));
  projected.uv_max = saturate(max(uv_a, uv_b));

  projected.min_depth = -perspective.z + perspective.w / near_depth;
  return all(projected.uv_max > projected.uv_min);
}

struct MipFootprint {
  uint mip;
  uint2 texel_min;
  uint2 texel_max;
};

MipFootprint depth_footprint(ProjectedSphere projected, uint2 extent) {
  const uint2 last = extent - 1u;
  uint2 lo = min(uint2(projected.uv_min * float2(extent)), last);
  uint2 hi = min(uint2(projected.uv_max * float2(extent)), last);

  // At mip m a 2x2 quad spans at most 2^(m+1) base texels per axis. Start at the
  // finest possible mip, then check whether alignment makes the bounds touch a third texel.
  const uint2 delta = hi - lo;
  uint mip = uint(firstbithigh(max(max(delta.x, delta.y), 1u)));
  lo >>= mip;
  hi >>= mip;
  if (any(hi - lo > 1u)) {
    ++mip;
    lo >>= 1u;
    hi >>= 1u;
  }
  return { mip, lo, hi };
}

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

uint divide_round_up(uint count, uint divisor) {
  return count / divisor + uint(count % divisor != 0);
}

uint2 dispatch_grid(uint count, uint width) {
  return uint2(min(count, width), divide_round_up(count, width));
}

uint grid_index(uint2 group, uint width) {
  return group.y * width + group.x;
}

float4 unpack_rgba8(uint color) {
  return float4(color & 255u, (color >> 8) & 255u, (color >> 16) & 255u, color >> 24) / 255.0f;
}

float3 unpack_snorm8_xyz(uint packed) {
  return float3(int(packed << 24) >> 24, int(packed << 16) >> 24, int(packed << 8) >> 24) / 127.0f;
}

float4 uv_to_clip(float2 uv) {
  return float4(uv * 2.0f - 1.0f, 0.0f, 1.0f);
}

float2 fullscreen_triangle_uv(uint vertex_id) {
  return float2((vertex_id << 1) & 2u, vertex_id & 2u);
}
