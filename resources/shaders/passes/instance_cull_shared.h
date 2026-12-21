#pragma once

#include "instance_cull_prep_shared.h"
#include "meshlet_cull_shared.h"
#include "read_ptr_shared.h"

struct InstanceCullPassRoot {
  ReadPtr<InstanceGPUData> instance_datas;
  ReadPtr<Mesh2GPUData> meshes;
  MeshletRange* output_meshlet_ranges;
  ComputeDispatchParams* output_vis_count;
  uint32 instance_count;
  uint32 paddington[3];
};
