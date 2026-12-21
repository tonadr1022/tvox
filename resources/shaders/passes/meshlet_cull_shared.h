#pragma once

#include "NoGraphicsAPIUtility/shader_types.h"
#include "meshlet2_shared.h"
#include "read_ptr_shared.h"

struct MeshletRange {
  uint32 instance_id;
  uint32 meshlet_base_id_in_instance;
  uint32 meshlet_count; // 32 or less.
  uint32 pad;
  // each thread of meshlet cull processes one meshlet.
};

struct MeshDispatchParams {
  Atomic<uint32> group_count_x;
  uint32 group_count_y;
  uint32 group_count_z;
  uint32 pad;
};

struct MeshletCullPassRoot {
  ReadPtr<InstanceGPUData> instances;
  ReadPtr<MeshletRange> meshlet_ranges;
  ReadPtr<Mesh2GPUData> meshes;
  MeshletWorkItem* output_work_items;
  MeshDispatchParams* output_dispatch;
  uint32* pad;
};
