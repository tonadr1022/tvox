#include "build_instance_meshlet_ranges_shared.h"
#include "NoGraphicsAPI/shader.slang"
#include "math.slang"

GPU_ROOT(BuildInstanceMeshletRangesRoot, g_root)

groupshared Atomic<uint> s_group_range_count;
groupshared uint s_first_output_range;

[shader("compute")]
[numthreads(INSTANCE_RANGE_BUILD_THREADS, 1, 1)]
void cs_build_instance_meshlet_ranges(uint lane_index: SV_GroupThreadID, uint instance_index: SV_DispatchThreadID) {
  if (lane_index == 0) {
    s_group_range_count.store(0);
  }

  GroupMemoryBarrierWithGroupSync();

  bool has_valid_mesh = instance_index < g_root.instance_count;
  uint instance_range_count = 0;
  uint meshlet_count = 0;

  if (has_valid_mesh) {
    const InstanceGPUData instance = g_root.instances[instance_index];
    has_valid_mesh = has_valid_mesh && instance.mesh_id != 0xFFFFFFFF;
    if (has_valid_mesh) {
      const MeshGPUData mesh = g_root.meshes[instance.mesh_id];
      instance_range_count =
          divide_round_up(mesh.meshlet_count, MESHLET_CULL_THREADS);
      meshlet_count = mesh.meshlet_count;
    }
  }

  uint instance_range_offset = 0;
  if (has_valid_mesh) {
    instance_range_offset =
        s_group_range_count.add(instance_range_count);
  }

  GroupMemoryBarrierWithGroupSync();

  if (lane_index == 0) {
    uint group_range_count = s_group_range_count.load();
    if (group_range_count > 0) {
      s_first_output_range = g_root.primary_cull_dispatch_args.group_count_x.add(group_range_count);
    }
  }

  GroupMemoryBarrierWithGroupSync();

  if (has_valid_mesh) {
    for (uint instance_range_index = 0; instance_range_index < instance_range_count;
         instance_range_index++) {
      uint first_meshlet_index = instance_range_index * MESHLET_CULL_THREADS;
      InstanceMeshletRange meshlet_range;
      meshlet_range.instance_id = instance_index;
      meshlet_range.first_meshlet_index = first_meshlet_index;
      meshlet_range.meshlet_count = min(MESHLET_CULL_THREADS, meshlet_count - first_meshlet_index);
      meshlet_range.pad = 0;

      g_root.meshlet_ranges[s_first_output_range + instance_range_offset + instance_range_index] =
          meshlet_range;
    }
  }
}
