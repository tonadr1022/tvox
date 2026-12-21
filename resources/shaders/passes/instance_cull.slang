#include "instance_cull_shared.h"
#include "NoGraphicsAPI/shader.slang"

GPU_ROOT(InstanceCullPassRoot, g_root)

groupshared Atomic<uint> s_meshlet_cull_work_group_item_count;
groupshared uint s_base;

[shader("compute")]
[numthreads(MESHLET2_TASK_GROUP_SIZE, 1, 1)]
void cs_main(uint thread_idx: SV_GroupThreadID, uint dispatch_thread_idx: SV_DispatchThreadID) {
  // TODO: bound check

  if (thread_idx == 0) {
    s_meshlet_cull_work_group_item_count.store(0);
  }

  GroupMemoryBarrierWithGroupSync();

  bool visible = dispatch_thread_idx < g_root.instance_count;
  uint meshlet_cull_work_group_item_count_for_mesh = 0;
  uint meshlet_count = 0;
  if (visible) {
    const InstanceGPUData instance = g_root.instance_datas[dispatch_thread_idx];
    visible = visible && instance.mesh_id != 0xFFFFFFFF;
    const Mesh2GPUData mesh = g_root.meshes[instance.mesh_id];

    meshlet_cull_work_group_item_count_for_mesh =
        (mesh.meshlet_count + MESHLET2_TASK_GROUP_SIZE - 1) / MESHLET2_TASK_GROUP_SIZE;
    meshlet_count = mesh.meshlet_count;
  }

  uint output_thread_idx = 0;
  if (visible) {
    output_thread_idx =
        s_meshlet_cull_work_group_item_count.add(meshlet_cull_work_group_item_count_for_mesh);
  }

  GroupMemoryBarrierWithGroupSync();

  if (thread_idx == 0) {
    uint visible_count = s_meshlet_cull_work_group_item_count.load();
    if (visible_count > 0) {
      s_base = g_root.output_vis_count.group_count_x.add(visible_count);
    }
  }

  GroupMemoryBarrierWithGroupSync();

  if (visible) {
    for (uint meshlet_cull_item_i = 0;
         meshlet_cull_item_i < meshlet_cull_work_group_item_count_for_mesh; meshlet_cull_item_i++) {
      uint base_idx = meshlet_cull_item_i * MESHLET2_TASK_GROUP_SIZE;
      MeshletRange meshlet_range;
      meshlet_range.instance_id = dispatch_thread_idx;
      meshlet_range.meshlet_base_id_in_instance = base_idx;
      meshlet_range.meshlet_count = min(MESHLET2_TASK_GROUP_SIZE, meshlet_count - base_idx);
      meshlet_range.pad = 0;
      g_root.output_meshlet_ranges[s_base + output_thread_idx + meshlet_cull_item_i] =
          meshlet_range;
    }
  }

  // output
}
