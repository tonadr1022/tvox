#include "instance_cull_shared.h"
#include "NoGraphicsAPI/shader.slang"

GPU_ROOT(InstanceCullPassRoot, g_root)

groupshared Atomic<uint> s_visible_count;
groupshared uint s_base;

[shader("compute")]
[numthreads(MESHLET2_TASK_GROUP_SIZE, 1, 1)]
void cs_main(uint thread_idx: SV_GroupThreadID, uint dispatch_thread_idx: SV_DispatchThreadID) {
  if (thread_idx == 0) {
    s_visible_count.store(0);
  }

  GroupMemoryBarrierWithGroupSync();

  const InstanceGPUData instance = g_root.instance_datas[dispatch_thread_idx];
  bool visible = instance.mesh_id != 0xFFFFFFFF;
  const Mesh2GPUData mesh = g_root.meshes[instance.mesh_id];

  visible = visible && dispatch_thread_idx < g_root.instance_count;

  uint meshlet_range_count_for_mesh =
      (mesh.meshlet_count + MESHLET2_TASK_GROUP_SIZE - 1) / MESHLET2_TASK_GROUP_SIZE;

  uint output_thread_idx = 0;
  if (visible) {
    output_thread_idx = s_visible_count.add(meshlet_range_count_for_mesh);
  }

  GroupMemoryBarrierWithGroupSync();

  if (thread_idx == 0) {
    uint visible_count = s_visible_count.load();
    if (visible_count > 0) {
      s_base = g_root.output_vis_count.count.add(visible_count);
    }
  }

  GroupMemoryBarrierWithGroupSync();

  if (visible) {
    for (uint work_item_idx = 0, i = 0; work_item_idx < mesh.meshlet_count;
         work_item_idx += MESHLET2_TASK_GROUP_SIZE, i++) {
      MeshletRange meshlet_range;
      meshlet_range.instance_id = dispatch_thread_idx;
      meshlet_range.meshlet_base_id_in_instance = work_item_idx;
      meshlet_range.meshlet_count =
          min(MESHLET2_TASK_GROUP_SIZE, mesh.meshlet_count - work_item_idx);
      g_root.output_meshlet_ranges[s_base + output_thread_idx + i] = meshlet_range;
    }
  }

  // output
}
