#pragma once

#include "cull_meshlets_shared.h"
#include "reset_meshlet_range_count_shared.h"
#include "shader_base.h"

#define INSTANCE_RANGE_BUILD_THREADS 64

struct BuildInstanceMeshletRangesRoot {
  ReadPtr<InstanceGPUData> instances;
  ReadPtr<MeshGPUData> meshes;
  InstanceMeshletRange* meshlet_ranges;
  ComputeIndirectArgs* primary_cull_dispatch_args; // X accumulates the range count.
  uint32 instance_count;
  uint32 padding[3];
};
