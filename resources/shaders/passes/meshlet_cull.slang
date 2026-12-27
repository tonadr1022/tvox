#include "meshlet_cull_shared.h"
#include "NoGraphicsAPI/shader.slang"

GPU_ROOT(MeshletCullPassRoot, g_root);

groupshared Atomic<uint> s_visible_count;
groupshared Atomic<uint> s_deferred_count;
groupshared Atomic<uint> s_triangle_count;
groupshared uint s_visible_base;
groupshared uint s_deferred_base;

// Transform a local-space bounding sphere (center.xyz, radius.w) into world space.
//
// For a general 3x3 linear transform A = [x y z] (which may include non-uniform scale or shear),
// the exact worst-case radius multiplier is the largest singular value of A:
//   sigma_max(A) = sqrt(lambda_max(G)),   where G = A^T A is the 3x3 Gram matrix:
//       [ x.x  x.y  x.z ]
//   G = [ y.x  y.y  y.z ]
//       [ z.x  z.y  z.z ]
//
// Rather than solving a cubic for the exact eigenvalues of G, we bound lambda_max(G) using
// Gershgorin's circle theorem (equivalently ||G||_inf): every eigenvalue lies within some
// row's disk centered at G_ii with radius sum_{j != i} |G_ij|, so:
//   lambda_max(G) <= max_i (G_ii + sum_{j != i} |G_ij|).
// Taking sqrt gives a conservative upper bound that is exact whenever the columns are orthogonal
// (pure rotation + uniform/non-uniform scale, where all off-diagonal dot products are 0).
float4 world_bounding_sphere(InstanceGPUData instance, MeshletGPUData meshlet) {
  const float3 center = mul(instance.transform, float4(meshlet.center_radius.xyz, 1.0)).xyz;
  const float3 x = mul(instance.transform, float4(1.0, 0.0, 0.0, 0.0)).xyz;
  const float3 y = mul(instance.transform, float4(0.0, 1.0, 0.0, 0.0)).xyz;
  const float3 z = mul(instance.transform, float4(0.0, 0.0, 1.0, 0.0)).xyz;
  const float xy = abs(dot(x, y));
  const float xz = abs(dot(x, z));
  const float yz = abs(dot(y, z));
  const float scale = sqrt(max(dot(x, x) + xy + xz,
                               max(dot(y, y) + xy + yz, dot(z, z) + xz + yz)));
  return float4(center, meshlet.center_radius.w * scale);
}

// Frustum planes have unit inward-pointing normals (dot(n, p) + d >= 0 is inside).
// The sphere is completely outside a plane iff its center's signed distance is < -radius.
bool is_sphere_in_frustum(float4 sphere) {
  for (uint i = 0; i < 6; ++i) {
    const float4 plane = g_root.frustum_planes[i];
    if (dot(plane.xyz, sphere.xyz) + plane.w < -sphere.w) {
      return false;
    }
  }
  return true;
}

// Niagara normal-cone backface culling using the world bounding sphere (no cone apex required):
//   dot(center - camera_position, cone_axis) >= cone_cutoff * length(center - camera_position) + radius
// Transforms the cone axis by the cofactor matrix of the instance 3x3 linear transform to handle
// non-uniform scale; mirrored or degenerate transforms (det <= 0) conservatively skip culling.
bool is_meshlet_cone_culled(InstanceGPUData instance, MeshletGPUData meshlet, float4 sphere) {
  const int cutoff_s8 = int(meshlet.cone_axis_cutoff) >> 24;
  if (cutoff_s8 >= 127) {
    return false;
  }
  const float3 local_axis = float3(int(meshlet.cone_axis_cutoff << 24) >> 24,
                                   int(meshlet.cone_axis_cutoff << 16) >> 24,
                                   int(meshlet.cone_axis_cutoff << 8) >> 24) /
                            127.0f;
  const float cone_cutoff = float(cutoff_s8) / 127.0f;

  const float3 x = mul(instance.transform, float4(1.0, 0.0, 0.0, 0.0)).xyz;
  const float3 y = mul(instance.transform, float4(0.0, 1.0, 0.0, 0.0)).xyz;
  const float3 z = mul(instance.transform, float4(0.0, 0.0, 1.0, 0.0)).xyz;
  const float3 cx = cross(y, z);
  if (dot(x, cx) <= 0.0f) {
    return false;
  }
  const float3 cy = cross(z, x);
  const float3 cz = cross(x, y);
  const float3 world_axis_unnorm = cx * local_axis.x + cy * local_axis.y + cz * local_axis.z;
  const float axis_len_sq = dot(world_axis_unnorm, world_axis_unnorm);
  if (axis_len_sq <= 1e-12f) {
    return false;
  }
  const float3 cone_axis = world_axis_unnorm * rsqrt(axis_len_sq);
  const float3 to_center = sphere.xyz - g_root.camera_position.xyz;
  return dot(to_center, cone_axis) >= cone_cutoff * length(to_center) + sphere.w;
}

// Conservative screen-space Hi-Z occlusion test for a world-space bounding sphere.
bool is_sphere_occluded(float4 sphere) {
  if (g_root.hiz.mip_count == 0) {
    return false;
  }

  // Right-handed view space looks down -Z, so positive distance in front of the camera is -z.
  // If the sphere's nearest point touches or lies behind the near plane, perspective bounds
  // degenerate, so conservatively treat it as visible.
  const float3 view_center = mul(g_root.hiz.view, float4(sphere.xyz, 1.0)).xyz;
  const float view_depth = -view_center.z;
  const float radius = sphere.w + 0.0001f;
  const float near_depth = view_depth - radius;
  if (near_depth <= g_root.hiz.near_plane) {
    return false;
  }

  // Analytic screen-space AABB via exact silhouette tangents (Mara & McGuire / Lengyel).
  //
  // In the XZ plane, a ray from the eye (0, 0) with slope t = X / Z (line X - t*Z = 0) is tangent
  // to the circle at (x, d) of radius r when its perpendicular distance to (x, d) equals r:
  //   |x - t*d| / sqrt(1 + t^2) = r
  // Squaring and collecting powers of t yields:
  //   (d^2 - r^2) * t^2 - 2*x*d * t + (x^2 - r^2) = 0
  // Solving with the quadratic formula (cancelling the factor of 2):
  //   denom        = d^2 - r^2 = (d - r) * (d + r)          (> 0 since d > r)
  //   discriminant = (x*d)^2 - (d^2 - r^2)*(x^2 - r^2)
  //                = r^2 * (x^2 + d^2 - r^2) = r^2 * (x^2 + denom)
  //   spread       = r * sqrt(x^2 + denom)
  //   t_min, t_max = (x*d +- spread) / denom
  //
  // The same derivation holds independently in the YZ plane. Multiplying slopes by the projection
  // scale (P_00, P_11) converts to NDC [-1, 1] (with P_11 already encoding Y-down texture rows),
  // and (* 0.5 + 0.5) maps NDC to screen UVs [0, 1].
  const float denom = (view_depth - radius) * (view_depth + radius);
  const float2 spread = radius * sqrt(view_center.xy * view_center.xy + denom);
  const float2 scale = g_root.hiz.perspective.xy * (0.5f / denom);
  const float2 uv_a = (view_center.xy * view_depth - spread) * scale + 0.5f;
  const float2 uv_b = (view_center.xy * view_depth + spread) * scale + 0.5f;
  const float2 uv_min = saturate(min(uv_a, uv_b));
  const float2 uv_max = saturate(max(uv_a, uv_b));
  if (any(uv_max <= uv_min)) {
    return false;
  }

  // Map screen UVs [0, 1] into the active half-res sub-rect of the padded POT pyramid, then pick
  // the coarsest mip where the projected footprint is <= 1 texel wide/tall (at most 2x2 texels).
  const float2 hiz_uv_min = uv_min * g_root.hiz.uv_scale;
  const float2 hiz_uv_max = uv_max * g_root.hiz.uv_scale;
  const float2 footprint = (hiz_uv_max - hiz_uv_min) * float2(g_root.hiz.extent);
  const float footprint_max = max(footprint.x, footprint.y);
  uint mip = min(uint(ceil(log2(max(footprint_max, 1.0f)))), g_root.hiz.mip_count - 1u);
  uint2 mip_size = max(g_root.hiz.extent >> mip, 1u);
  // Clamp to the active region written by depth_reduce so uv_max == 1.0 never reads unwritten
  // POT padding texels.
  uint2 active_mip_size = max((g_root.hiz.active_extent + ((1u << mip) - 1u)) >> mip, 1u);
  uint2 texel_max_bound = min(mip_size, active_mip_size) - 1u;
  uint2 texel_min = min(uint2(hiz_uv_min * float2(mip_size)), texel_max_bound);
  uint2 texel_max = min(uint2(hiz_uv_max * float2(mip_size)), texel_max_bound);
  // A boundary landing on an exact texel edge can round texel_max - texel_min to 2; stepping up
  // one mip and right-shifting by 1 (exact because extent is POT) guarantees a <= 2x2 footprint.
  if (any(texel_max - texel_min > 1u) && mip + 1u < g_root.hiz.mip_count) {
    ++mip;
    texel_min >>= 1u;
    texel_max >>= 1u;
  }

  // Project the sphere's closest point (z_v = -near_depth) to standard-Z NDC depth [0, 1]:
  //   z_clip = P_22 * (-near_depth) + P_23,   w_clip = near_depth
  //   z_ndc  = z_clip / w_clip = -P_22 + P_23 / near_depth
  // Under standard depth (0 = near, 1 = far), the pyramid stores the max (farthest) depth per
  // texel, so the sphere is occluded iff its nearest point is strictly farther than the farthest
  // occluder depth under its footprint (plus ~2 ULPs near 1.0 for projection rounding).
  const float sphere_min_depth = -g_root.hiz.perspective.z + g_root.hiz.perspective.w / near_depth;
  Texture2D<float> hiz = gpu_texture<Texture2D<float>>(g_root.hiz.texture_index);
  const float depth_bias = 0.00000012f;
  if (sphere_min_depth <= hiz.Load(int3(texel_min, mip)) + depth_bias) {
    return false;
  }
  if (all(texel_min == texel_max)) {
    return true;
  }
  const float hiz_max_depth =
      max(hiz.Load(int3(texel_max.x, texel_min.y, mip)),
          max(hiz.Load(int3(texel_min.x, texel_max.y, mip)), hiz.Load(int3(texel_max, mip))));
  return sphere_min_depth > hiz_max_depth + depth_bias;
}

[shader("compute")]
[numthreads(MESHLET2_TASK_GROUP_SIZE, 1, 1)]
void cs_cull_primary(uint thread_idx: SV_GroupIndex, uint2 group: SV_GroupID) {
  const uint group_index = group.y * MESHLET_GRID_WIDTH + group.x;
  if (group_index >= g_root.state->primary_range_count) {
    return;
  }

  const MeshletRange range = g_root.meshlet_ranges[group_index];
  MeshletDraw draw = {};
  draw.instance_id = range.instance_id;
  draw.meshlet_idx_in_instance = range.meshlet_base_id_in_instance + thread_idx;

  bool visible = false;
  bool deferred = false;
  uint triangles = 0;
  if (thread_idx < range.meshlet_count) {
    const InstanceGPUData instance = g_root.instances[draw.instance_id];
    const MeshletGPUData meshlet =
        g_root.meshes[instance.mesh_id].meshlets[draw.meshlet_idx_in_instance];
    const float4 sphere = world_bounding_sphere(instance, meshlet);
    if (is_sphere_in_frustum(sphere) && !is_meshlet_cone_culled(instance, meshlet, sphere)) {
      visible = !is_sphere_occluded(sphere);
      deferred = !visible;
      if (visible) {
        triangles = meshlet.packed_counts >> 16u;
      }
    }
  }

  const uint wave_visible_count = WaveActiveSum(uint(visible));
  const uint wave_visible_slot = WavePrefixSum(uint(visible));
  const uint wave_triangles = WaveActiveSum(triangles);
  const uint wave_deferred_count = WaveActiveSum(uint(deferred));
  const uint wave_deferred_slot = WavePrefixSum(uint(deferred));

  uint visible_index = 0;
  uint deferred_index = 0;
  if (WaveGetLaneCount() >= MESHLET2_TASK_GROUP_SIZE) {
    uint visible_base = 0;
    if (WaveIsFirstLane() && wave_visible_count != 0) {
      visible_base = g_root.state->primary.draw_count.add(wave_visible_count);
      g_root.state->primary.triangle_count.add(wave_triangles);
    }
    visible_index = WaveReadLaneFirst(visible_base) + wave_visible_slot;

    uint deferred_base = 0;
    if (WaveIsFirstLane() && wave_deferred_count != 0) {
      deferred_base = g_root.state->deferred_count.add(wave_deferred_count);
    }
    deferred_index = WaveReadLaneFirst(deferred_base) + wave_deferred_slot;
  } else {
    if (thread_idx == 0) {
      s_visible_count.store(0);
      s_deferred_count.store(0);
      s_triangle_count.store(0);
    }
    GroupMemoryBarrierWithGroupSync();

    uint wave_visible_base = 0;
    if (WaveIsFirstLane() && wave_visible_count != 0) {
      wave_visible_base = s_visible_count.add(wave_visible_count);
      s_triangle_count.add(wave_triangles);
    }
    uint wave_deferred_base = 0;
    if (WaveIsFirstLane() && wave_deferred_count != 0) {
      wave_deferred_base = s_deferred_count.add(wave_deferred_count);
    }
    GroupMemoryBarrierWithGroupSync();

    if (thread_idx == 0) {
      const uint visible_count = s_visible_count.load();
      if (visible_count != 0) {
        s_visible_base = g_root.state->primary.draw_count.add(visible_count);
        g_root.state->primary.triangle_count.add(s_triangle_count.load());
      }
      const uint deferred_count = s_deferred_count.load();
      if (deferred_count != 0) {
        s_deferred_base = g_root.state->deferred_count.add(deferred_count);
      }
    }
    GroupMemoryBarrierWithGroupSync();

    visible_index = s_visible_base + WaveReadLaneFirst(wave_visible_base) + wave_visible_slot;
    deferred_index = s_deferred_base + WaveReadLaneFirst(wave_deferred_base) + wave_deferred_slot;
  }

  if (visible) {
    g_root.visible_draws[visible_index] = draw;
  } else if (deferred) {
    g_root.deferred_draws[deferred_index] = draw;
  }
}

[shader("compute")]
[numthreads(MESHLET2_TASK_GROUP_SIZE, 1, 1)]
void cs_cull_retest(uint thread_idx: SV_GroupIndex, uint2 group: SV_GroupID) {
  const uint group_index = group.y * MESHLET_GRID_WIDTH + group.x;
  const uint deferred_count = g_root.state->deferred_count.load();
  if (group_index * MESHLET2_TASK_GROUP_SIZE >= deferred_count) {
    return;
  }

  const uint deferred_index = group_index * MESHLET2_TASK_GROUP_SIZE + thread_idx;
  MeshletDraw draw = {};
  bool visible = false;
  uint triangles = 0;
  if (deferred_index < deferred_count) {
    draw = g_root.deferred_draws[deferred_index];
    const InstanceGPUData instance = g_root.instances[draw.instance_id];
    const MeshletGPUData meshlet =
        g_root.meshes[instance.mesh_id].meshlets[draw.meshlet_idx_in_instance];
    const float4 sphere = world_bounding_sphere(instance, meshlet);
    if (!is_sphere_occluded(sphere)) {
      visible = true;
      triangles = meshlet.packed_counts >> 16u;
    }
  }

  const uint wave_visible_count = WaveActiveSum(uint(visible));
  const uint wave_visible_slot = WavePrefixSum(uint(visible));
  const uint wave_triangles = WaveActiveSum(triangles);

  uint visible_index = 0;
  if (WaveGetLaneCount() >= MESHLET2_TASK_GROUP_SIZE) {
    uint visible_base = 0;
    if (WaveIsFirstLane() && wave_visible_count != 0) {
      visible_base = g_root.state->retest.draw_count.add(wave_visible_count);
      g_root.state->retest.triangle_count.add(wave_triangles);
    }
    visible_index = WaveReadLaneFirst(visible_base) + wave_visible_slot;
  } else {
    if (thread_idx == 0) {
      s_visible_count.store(0);
      s_triangle_count.store(0);
    }
    GroupMemoryBarrierWithGroupSync();

    uint wave_visible_base = 0;
    if (WaveIsFirstLane() && wave_visible_count != 0) {
      wave_visible_base = s_visible_count.add(wave_visible_count);
      s_triangle_count.add(wave_triangles);
    }
    GroupMemoryBarrierWithGroupSync();

    if (thread_idx == 0) {
      const uint visible_count = s_visible_count.load();
      if (visible_count != 0) {
        s_visible_base = g_root.state->retest.draw_count.add(visible_count);
        g_root.state->retest.triangle_count.add(s_triangle_count.load());
      }
    }
    GroupMemoryBarrierWithGroupSync();

    visible_index = s_visible_base + WaveReadLaneFirst(wave_visible_base) + wave_visible_slot;
  }

  if (visible) {
    g_root.visible_draws[visible_index] = draw;
  }
}
