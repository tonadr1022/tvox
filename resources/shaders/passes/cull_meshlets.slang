#include "cull_meshlets_shared.h"
#include "NoGraphicsAPI/shader.slang"
#include "math.slang"

// Conservative screen-space Hi-Z occlusion test for a world-space bounding sphere.
bool is_sphere_occluded(HiZOcclusionParams hiz, float4 sphere) {
  if (hiz.mip_count == 0) {
    return false;
  }

  ProjectedSphere projected;
  if (!project_sphere(sphere, hiz.view, hiz.perspective, hiz.near_plane, projected)) {
    return false;
  }
  const MipFootprint footprint = depth_footprint(projected, hiz.extent);
  const uint mip = footprint.mip;
  const uint2 texel_min = footprint.texel_min;
  const uint2 texel_max = footprint.texel_max;

  // Under standard depth (0 = near, 1 = far), the pyramid stores the max depth per
  // texel, so the sphere is occluded iff its nearest point is strictly farther than the farthest
  // occluder depth under its footprint
  Texture2D<float> depth_pyramid = gpu_texture<Texture2D<float>>(hiz.texture_index);
  const float depth_bias = 0.00000012f;
  if (projected.min_depth <= depth_pyramid.Load(int3(texel_min, mip)) + depth_bias) {
    return false;
  }
  if (all(texel_min == texel_max)) {
    return true;
  }
  const float hiz_max_depth =
      max(depth_pyramid.Load(int3(texel_max.x, texel_min.y, mip)),
          max(depth_pyramid.Load(int3(texel_min.x, texel_max.y, mip)),
              depth_pyramid.Load(int3(texel_max, mip))));
  return projected.min_depth > hiz_max_depth + depth_bias;
}

void append_visible_meshlet(MeshletCullOutput output, MeshletInstanceRef meshlet_ref, uint triangle_count) {
  const uint index = output.counts->meshlet_count.add(1u);
  output.counts->triangle_count.add(triangle_count);
  output.visible_meshlets[index] = meshlet_ref;
}

bool is_meshlet_cone_culled(InstanceGPUData instance, MeshletGPUData meshlet, float4 sphere,
                            float3 camera_position) {
  const int cutoff_s8 = int(meshlet.cone_axis_cutoff) >> 24;
  if (cutoff_s8 >= 127 || instance.scale <= 0.0f) {
    return false;
  }
  const float3 local_axis = unpack_snorm8_xyz(meshlet.cone_axis_cutoff);
  const float cone_cutoff = float(cutoff_s8) / 127.0f;

  const float3 cone_axis = rotate_direction(instance.orientation, local_axis);
  return is_cone_backfacing(sphere, camera_position, cone_axis, cone_cutoff);
}

[shader("compute")]
[numthreads(MESHLET_CULL_THREADS, 1, 1)]
void cs_cull_primary_meshlets(GPU_ENTRY_ROOT(CullPrimaryMeshletsRoot), uint thread_idx: SV_GroupIndex,
                    uint2 group: SV_GroupID) {
  const uint group_index = grid_index(group, MESHLET_DISPATCH_GRID_WIDTH);
  if (group_index >= *g_entry_root.range_count) {
    return;
  }

  const InstanceMeshletRange range = g_entry_root.meshlet_ranges[group_index];
  if (thread_idx >= range.meshlet_count) {
    return;
  }

  MeshletInstanceRef meshlet_ref = {};
  meshlet_ref.instance_id = range.instance_id;
  meshlet_ref.meshlet_index = range.first_meshlet_index + thread_idx;
  const InstanceGPUData instance = g_entry_root.instances[meshlet_ref.instance_id];
  const MeshletGPUData meshlet =
      g_entry_root.meshes[instance.mesh_id].meshlets[meshlet_ref.meshlet_index];
  const float4 sphere = transform_sphere(instance, meshlet.center_radius);
  if (!is_sphere_in_frustum(sphere, g_entry_root.frustum_planes) ||
      is_meshlet_cone_culled(instance, meshlet, sphere, g_entry_root.camera_position.xyz)) {
    return;
  }

  if (is_sphere_occluded(g_entry_root.hiz, sphere)) {
    const uint index = g_entry_root.deferred.count->add(1u);
    g_entry_root.deferred.meshlets[index] = meshlet_ref;
    return;
  }

  append_visible_meshlet(g_entry_root.output, meshlet_ref, meshlet.packed_counts >> 16u);
}

[shader("compute")]
[numthreads(MESHLET_CULL_THREADS, 1, 1)]
void cs_retest_deferred_meshlets(GPU_ENTRY_ROOT(RetestDeferredMeshletsRoot), uint thread_idx: SV_GroupIndex,
                    uint2 group: SV_GroupID) {
  const uint group_index = grid_index(group, MESHLET_DISPATCH_GRID_WIDTH);
  const uint deferred_index = group_index * MESHLET_CULL_THREADS + thread_idx;
  if (deferred_index >= g_entry_root.deferred.count->load()) {
    return;
  }

  const MeshletInstanceRef meshlet_ref = g_entry_root.deferred.meshlets[deferred_index];
  const InstanceGPUData instance = g_entry_root.instances[meshlet_ref.instance_id];
  const MeshletGPUData meshlet =
      g_entry_root.meshes[instance.mesh_id].meshlets[meshlet_ref.meshlet_index];
  if (is_sphere_occluded(g_entry_root.hiz, transform_sphere(instance, meshlet.center_radius))) {
    return;
  }

  append_visible_meshlet(g_entry_root.output, meshlet_ref, meshlet.packed_counts >> 16u);
}
