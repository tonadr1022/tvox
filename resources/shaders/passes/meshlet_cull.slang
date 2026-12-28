#include "meshlet_cull_shared.h"
#include "NoGraphicsAPI/shader.slang"
#include "math.slang"

GPU_ROOT(MeshletCullPassRoot, g_root);

bool is_meshlet_cone_culled(InstanceGPUData instance, MeshletGPUData meshlet, float4 sphere) {
  const int cutoff_s8 = int(meshlet.cone_axis_cutoff) >> 24;
  if (cutoff_s8 >= 127 || instance.scale <= 0.0f) {
    return false;
  }
  const float3 local_axis = unpack_snorm8_xyz(meshlet.cone_axis_cutoff);
  const float cone_cutoff = float(cutoff_s8) / 127.0f;

  const float3 cone_axis = rotate_direction(instance.orientation, local_axis);
  return is_cone_backfacing(sphere, g_root.camera_position.xyz, cone_axis, cone_cutoff);
}

// Conservative screen-space Hi-Z occlusion test for a world-space bounding sphere.
bool is_sphere_occluded(float4 sphere) {
  if (g_root.hiz.mip_count == 0) {
    return false;
  }

  ProjectedSphere projected;
  if (!project_sphere(sphere, g_root.hiz.view, g_root.hiz.perspective, g_root.hiz.near_plane,
                      projected)) {
    return false;
  }
  const MipFootprint footprint = depth_footprint(projected, g_root.hiz.extent);
  const uint mip = footprint.mip;
  const uint2 texel_min = footprint.texel_min;
  const uint2 texel_max = footprint.texel_max;

  // Under standard depth (0 = near, 1 = far), the pyramid stores the max depth per
  // texel, so the sphere is occluded iff its nearest point is strictly farther than the farthest
  // occluder depth under its footprint
  Texture2D<float> hiz = gpu_texture<Texture2D<float>>(g_root.hiz.texture_index);
  const float depth_bias = 0.00000012f;
  if (projected.min_depth <= hiz.Load(int3(texel_min, mip)) + depth_bias) {
    return false;
  }
  if (all(texel_min == texel_max)) {
    return true;
  }
  const float hiz_max_depth =
      max(hiz.Load(int3(texel_max.x, texel_min.y, mip)),
          max(hiz.Load(int3(texel_min.x, texel_max.y, mip)), hiz.Load(int3(texel_max, mip))));
  return projected.min_depth > hiz_max_depth + depth_bias;
}

[shader("compute")]
[numthreads(MESHLET2_TASK_GROUP_SIZE, 1, 1)]
void cs_cull_primary(uint thread_idx: SV_GroupIndex, uint2 group: SV_GroupID) {
  const uint group_index = grid_index(group, MESHLET_GRID_WIDTH);
  if (group_index >= g_root.state->primary_range_count) {
    return;
  }

  const MeshletRange range = g_root.meshlet_ranges[group_index];
  if (thread_idx >= range.meshlet_count) {
    return;
  }

  MeshletDraw draw = {};
  draw.instance_id = range.instance_id;
  draw.meshlet_idx_in_instance = range.meshlet_base_id_in_instance + thread_idx;
  const InstanceGPUData instance = g_root.instances[draw.instance_id];
  const MeshletGPUData meshlet =
      g_root.meshes[instance.mesh_id].meshlets[draw.meshlet_idx_in_instance];
  const float4 sphere = transform_sphere(instance, meshlet.center_radius);
  if (!is_sphere_in_frustum(sphere, g_root.frustum_planes) ||
      is_meshlet_cone_culled(instance, meshlet, sphere)) {
    return;
  }

  if (is_sphere_occluded(sphere)) {
    const uint index = g_root.state->deferred_count.add(1u);
    g_root.deferred_draws[index] = draw;
    return;
  }

  const uint index = g_root.state->primary.draw_count.add(1u);
  g_root.state->primary.triangle_count.add(meshlet.packed_counts >> 16u);
  g_root.visible_draws[index] = draw;
}

[shader("compute")]
[numthreads(MESHLET2_TASK_GROUP_SIZE, 1, 1)]
void cs_cull_retest(uint thread_idx: SV_GroupIndex, uint2 group: SV_GroupID) {
  const uint group_index = grid_index(group, MESHLET_GRID_WIDTH);
  const uint deferred_index = group_index * MESHLET2_TASK_GROUP_SIZE + thread_idx;
  if (deferred_index >= g_root.state->deferred_count.load()) {
    return;
  }

  const MeshletDraw draw = g_root.deferred_draws[deferred_index];
  const InstanceGPUData instance = g_root.instances[draw.instance_id];
  const MeshletGPUData meshlet =
      g_root.meshes[instance.mesh_id].meshlets[draw.meshlet_idx_in_instance];
  if (is_sphere_occluded(transform_sphere(instance, meshlet.center_radius))) {
    return;
  }

  const uint index = g_root.state->retest.draw_count.add(1u);
  g_root.state->retest.triangle_count.add(meshlet.packed_counts >> 16u);
  g_root.visible_draws[index] = draw;
}
