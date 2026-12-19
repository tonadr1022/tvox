#include "forward_pass_shared.h"
#include "material.slang"

GPU_ROOT(ForwardRoot, g_root)

struct VOut {
  float4 position : SV_Position;
  float2 uv;
  nointerpolation uint albedo_idx : TEXCOORD1;
  nointerpolation uint normal_idx : TEXCOORD2;
};

[shader("vertex")]
VOut vs_main(uint vert_idx: SV_VertexID) {
  VOut output;
  Vertex vertex = g_root.vertices[vert_idx];
  InstanceGPUData instance = g_root.instance_data[g_root.instance_id];
  MeshGPUData mesh = g_root.mesh_data[instance.mesh_id];
  MaterialGPUData material = g_root.material_data[mesh.material_id];
  float4 world_position =
      mul(float4x4(instance.transform, float4(0, 0, 0, 1)), float4(vertex.position, 1.0));
  output.position = mul(g_root.view_proj, world_position);
  output.albedo_idx = material.albedo_idx;
  output.normal_idx = material.normal_idx;
  output.uv = vertex.uv;

  return output;
}

[shader("fragment")]
float4 fs_main(VOut input) : SV_Target0 {
  return sample_base_color(input.normal_idx, input.uv);
}
