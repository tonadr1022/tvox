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

  bool visible = thread_idx < meshlet_range.meshlet_count; // TODO: culling

  uint output_thread_idx = 0;
  if (visible) {
    output_thread_idx = s_visible_count.add(1);
  }

  GroupMemoryBarrierWithGroupSync();

  // with the visible count, allocate slots in global atomic integer
  if (thread_idx == 0) {
    uint n = s_visible_count.load();
    if (n > 0) {
      s_base = g_root.output_dispatch->group_count_x.add(n);
    }
  }

  GroupMemoryBarrierWithGroupSync();

  if (visible) {
    MeshletWorkItem item;
    item.instance_id = meshlet_range.instance_id;
    item.meshlet_idx_in_instance = meshlet_range.meshlet_base_id_in_instance + thread_idx;
    g_root.output_work_items[s_base + output_thread_idx] = item;
  }
}
