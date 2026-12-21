#include "meshlet_cull_shared.h"
#include "NoGraphicsAPI/shader.slang"

GPU_ROOT(MeshletCullPassRoot, g_root)

groupshared Atomic<uint> s_visible_count;
groupshared uint s_base;

[shader("compute")]
[numthreads(MESHLET2_TASK_GROUP_SIZE, 1, 1)]
void cs_main(uint thread_idx: SV_GroupThreadID, uint group_idx: SV_GroupID) {
  if (thread_idx == 0) {
    s_visible_count.store(0);
  }

  GroupMemoryBarrierWithGroupSync();

  const MeshletRange meshlet_range = g_root.meshlet_ranges[group_idx];
  const InstanceGPUData instance = g_root.instances[meshlet_range.instance_id];
  const Mesh2GPUData mesh = g_root.meshes[instance.mesh_id];
  const MeshletGPUData meshlet =
      mesh.meshlets[meshlet_range.meshlet_base_id_in_instance + thread_idx];

  bool visible = thread_idx < meshlet_range.meshlet_count;
  if (visible) {
    const float3 center = mul(instance.transform, float4(meshlet.center_radius.xyz, 1.0)).xyz;
    const float3 axis_x = mul(instance.transform, float4(1.0, 0.0, 0.0, 0.0)).xyz;
    const float3 axis_y = mul(instance.transform, float4(0.0, 1.0, 0.0, 0.0)).xyz;
    const float3 axis_z = mul(instance.transform, float4(0.0, 0.0, 1.0, 0.0)).xyz;
    const float radius =
        meshlet.center_radius.w * max(length(axis_x), max(length(axis_y), length(axis_z)));
    for (uint plane_idx = 0; plane_idx < 6; ++plane_idx) {
      const float4 plane = g_root.frustum_planes[plane_idx];
      visible = visible && dot(plane.xyz, center) + plane.w >= -radius;
    }
    // TODO: cone + hi-z
  }

  uint output_thread_idx = 0;
  if (visible) {
    output_thread_idx = s_visible_count.add(1);
  }

  GroupMemoryBarrierWithGroupSync();

  if (thread_idx == 0) {
    uint n = s_visible_count.load();
    if (n > 0) {
      s_base = g_root.meshlet_draw_dispatch_params->group_count_x.add(n);
    }
  }

  GroupMemoryBarrierWithGroupSync();

  if (visible) {
    MeshletDraw draw;
    draw.instance_id = meshlet_range.instance_id;
    draw.meshlet_idx_in_instance = meshlet_range.meshlet_base_id_in_instance + thread_idx;
    g_root.output_meshlet_draws[s_base + output_thread_idx] = draw;
  }
}
