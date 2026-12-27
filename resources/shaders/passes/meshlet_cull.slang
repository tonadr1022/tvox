#include "meshlet_cull_shared.h"
#include "NoGraphicsAPI/shader.slang"

GPU_ROOT(MeshletCullPassRoot, g_root);

groupshared Atomic<uint> s_visible_count;
groupshared Atomic<uint> s_deferred_count;
groupshared Atomic<uint> s_triangle_count;
groupshared uint s_visible_base;
groupshared uint s_deferred_base;

float4 world_bounding_sphere(InstanceGPUData instance, MeshletGPUData meshlet) {
  const float3 center = mul(instance.transform, float4(meshlet.center_radius.xyz, 1.0)).xyz;
  const float3 x = mul(instance.transform, float4(1.0, 0.0, 0.0, 0.0)).xyz;
  const float3 y = mul(instance.transform, float4(0.0, 1.0, 0.0, 0.0)).xyz;
  const float3 z = mul(instance.transform, float4(0.0, 0.0, 1.0, 0.0)).xyz;
  // Bound the largest eigenvalue of the transform's Gram matrix.
  const float xy = abs(dot(x, y));
  const float xz = abs(dot(x, z));
  const float yz = abs(dot(y, z));
  const float scale = sqrt(max(dot(x, x) + xy + xz,
                               max(dot(y, y) + xy + yz, dot(z, z) + xz + yz)));
  return float4(center, meshlet.center_radius.w * scale);
}

bool is_sphere_in_frustum(float4 sphere) {
  for (uint i = 0; i < 6; ++i) {
    const float4 plane = g_root.frustum_planes[i];
    if (dot(plane.xyz, sphere.xyz) + plane.w < -sphere.w) {
      return false;
    }
  }
  return true;
}

bool is_sphere_occluded(float4 sphere) {
  if (g_root.hiz.mip_count == 0) {
    return false;
  }
  const float3 view_center = mul(g_root.hiz.view, float4(sphere.xyz, 1.0)).xyz;
  const float view_depth = -view_center.z;
  const float radius = sphere.w + 0.0001f;
  const float near_depth = view_depth - radius;
  if (near_depth <= g_root.hiz.near_plane) {
    return false;
  }

  // Tangents to the sphere give conservative screen-space bounds under perspective.
  const float denom = (view_depth - radius) * (view_depth + radius);
  const float2 spread = radius * sqrt(view_center.xy * view_center.xy + denom);
  // The graphics backends map the projection's Y-down NDC to texture rows.
  const float2 scale = g_root.hiz.perspective.xy * (0.5f / denom);
  const float2 uv_a = (view_center.xy * view_depth - spread) * scale + 0.5f;
  const float2 uv_b = (view_center.xy * view_depth + spread) * scale + 0.5f;
  const float2 uv_min = saturate(min(uv_a, uv_b));
  const float2 uv_max = saturate(max(uv_a, uv_b));
  if (any(uv_max <= uv_min)) {
    return false;
  }

  const float2 hiz_uv_min = uv_min * g_root.hiz.uv_scale;
  const float2 hiz_uv_max = uv_max * g_root.hiz.uv_scale;
  const float2 footprint = (hiz_uv_max - hiz_uv_min) * float2(g_root.hiz.extent);
  const float footprint_max = max(footprint.x, footprint.y);
  uint mip = min(uint(ceil(log2(max(footprint_max, 1.0f)))), g_root.hiz.mip_count - 1u);
  uint2 mip_size = max(g_root.hiz.extent >> mip, 1u);
  uint2 texel_min = min(uint2(hiz_uv_min * float2(mip_size)), mip_size - 1u);
  uint2 texel_max = min(uint2(hiz_uv_max * float2(mip_size)), mip_size - 1u);
  // A boundary at an exact texel coordinate can round into the next texel.
  if (any(texel_max - texel_min > 1u) && mip + 1u < g_root.hiz.mip_count) {
    ++mip;
    texel_min >>= 1u;
    texel_max >>= 1u;
  }

  const float sphere_min_depth = -g_root.hiz.perspective.z + g_root.hiz.perspective.w / near_depth;
  Texture2D<float> hiz = gpu_texture<Texture2D<float>>(g_root.hiz.texture_index);
  // Allow about two float depth steps near 1.0 for projection rounding.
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
  if (thread_idx == 0) {
    s_visible_count.store(0);
    s_deferred_count.store(0);
    s_triangle_count.store(0);
  }
  GroupMemoryBarrierWithGroupSync();

  const MeshletRange range = g_root.meshlet_ranges[group_index];
  MeshletDraw draw = {};
  draw.instance_id = range.instance_id;
  draw.meshlet_idx_in_instance = range.meshlet_base_id_in_instance + thread_idx;

  bool visible = false;
  bool deferred = false;
  uint local_slot = 0;
  if (thread_idx < range.meshlet_count) {
    const InstanceGPUData instance = g_root.instances[draw.instance_id];
    const MeshletGPUData meshlet =
        g_root.meshes[instance.mesh_id].meshlets[draw.meshlet_idx_in_instance];
    const float4 sphere = world_bounding_sphere(instance, meshlet);
    if (is_sphere_in_frustum(sphere)) {
      visible = !is_sphere_occluded(sphere);
      deferred = !visible;
      if (visible) {
        local_slot = s_visible_count.add(1u);
        s_triangle_count.add(meshlet.triangle_count);
      } else {
        local_slot = s_deferred_count.add(1u);
      }
    }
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

  if (visible) {
    g_root.visible_draws[s_visible_base + local_slot] = draw;
  } else if (deferred) {
    g_root.deferred_draws[s_deferred_base + local_slot] = draw;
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
  if (thread_idx == 0) {
    s_visible_count.store(0);
    s_triangle_count.store(0);
  }
  GroupMemoryBarrierWithGroupSync();

  const uint deferred_index = group_index * MESHLET2_TASK_GROUP_SIZE + thread_idx;
  MeshletDraw draw = {};
  bool visible = false;
  uint local_slot = 0;
  if (deferred_index < deferred_count) {
    draw = g_root.deferred_draws[deferred_index];
    const InstanceGPUData instance = g_root.instances[draw.instance_id];
    const MeshletGPUData meshlet =
        g_root.meshes[instance.mesh_id].meshlets[draw.meshlet_idx_in_instance];
    const float4 sphere = world_bounding_sphere(instance, meshlet);
    if (!is_sphere_occluded(sphere)) {
      visible = true;
      local_slot = s_visible_count.add(1u);
      s_triangle_count.add(meshlet.triangle_count);
    }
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

  if (visible) {
    g_root.visible_draws[s_visible_base + local_slot] = draw;
  }
}
