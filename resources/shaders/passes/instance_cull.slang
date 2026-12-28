#include "instance_cull_shared.h"
#include "NoGraphicsAPI/shader.slang"
#include "math.slang"

GPU_ROOT(InstanceCullPassRoot, g_root)

groupshared Atomic<uint> s_meshlet_cull_work_group_item_count;
groupshared uint s_output_base;

[shader("compute")]
[numthreads(MESHLET2_TASK_GROUP_SIZE, 1, 1)]
void cs_main(uint thread_idx: SV_GroupThreadID, uint dispatch_thread_idx: SV_DispatchThreadID) {
  if (thread_idx == 0) {
    s_meshlet_cull_work_group_item_count.store(0);
  }

  GroupMemoryBarrierWithGroupSync();

  bool visible = dispatch_thread_idx < g_root.instance_count;
  uint meshlet_cull_work_group_item_count = 0;
  uint meshlet_count = 0;

  if (visible) {
    const InstanceGPUData instance = g_root.instance_datas[dispatch_thread_idx];
    visible = visible && instance.mesh_id != 0xFFFFFFFF;
    if (visible) {
      const MeshGPUData mesh = g_root.meshes[instance.mesh_id];
      meshlet_cull_work_group_item_count =
          divide_round_up(mesh.meshlet_count, MESHLET2_TASK_GROUP_SIZE);
      meshlet_count = mesh.meshlet_count;
    }
  }

  uint output_thread_idx = 0;
  if (visible) {
    output_thread_idx =
        s_meshlet_cull_work_group_item_count.add(meshlet_cull_work_group_item_count);
  }

  GroupMemoryBarrierWithGroupSync();

  if (thread_idx == 0) {
    uint n = s_meshlet_cull_work_group_item_count.load();
    if (n > 0) {
      s_output_base = g_root.meshlet_cull_dispatch_params.group_count_x.add(n);
    }
  }

  GroupMemoryBarrierWithGroupSync();

  if (visible) {
    for (uint meshlet_range_i = 0; meshlet_range_i < meshlet_cull_work_group_item_count;
         meshlet_range_i++) {
      uint meshlet_base_idx = meshlet_range_i * MESHLET2_TASK_GROUP_SIZE;
      MeshletRange meshlet_range;
      meshlet_range.instance_id = dispatch_thread_idx;
      meshlet_range.meshlet_base_id_in_instance = meshlet_base_idx;
      meshlet_range.meshlet_count = min(MESHLET2_TASK_GROUP_SIZE, meshlet_count - meshlet_base_idx);
      meshlet_range.pad = 0;

      g_root.output_meshlet_ranges[s_output_base + output_thread_idx + meshlet_range_i] =
          meshlet_range;
    }
  }

  // output
}
