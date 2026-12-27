#include "meshlet_pass_shared.h"
#include "NoGraphicsAPI/shader.slang"
#include "material.slang"

GPU_ROOT(Meshlet2PassRoot, g_root);

struct MeshletPOut {
  nointerpolation uint32 material_idx : TEXCOORD2;
};

struct MeshletVOut {
  float4 position : SV_Position;
  float2 uv : TEXCOORD0;
};

/*

meshlet might have 128 triangles.
this is 4 meshlet ranges given to the mesh shader. a mesh shader group only doing 1 item per thread,
is this bad...
why are we iterating more than the group size then?

mesh shader needs to be given a cmd, not a meshlet range.


*/

[outputtopology("triangle")]
[shader("mesh")]
// TODO: figure this out
[numthreads(32, 1, 1)]
void mesh_main(uint thread_idx: SV_GroupThreadID, uint2 group: SV_GroupID,
               out vertices MeshletVOut vertices[MESHLET2_MAX_VERTICES],
               out indices uint3 triangles[MESHLET2_MAX_TRIANGLES],
               out primitives MeshletPOut primitives[MESHLET2_MAX_TRIANGLES]) {
  const uint draw_index = g_root.draw_base + group.y * MESHLET_GRID_WIDTH + group.x;
  if (draw_index >= g_root.stats->draw_count.load()) {
    SetMeshOutputCounts(0, 0);
    return;
  }
  const MeshletDraw meshlet_draw = g_root.meshlet_draws[draw_index];
  const uint32 meshlet_idx_in_instance = meshlet_draw.meshlet_idx_in_instance;
  const InstanceGPUData instance = g_root.instances[meshlet_draw.instance_id];
  const MeshGPUData mesh = g_root.meshes[instance.mesh_id];
  const MeshletGPUData meshlet = mesh.meshlets[meshlet_idx_in_instance];
  const MaterialGPUData material = g_root.materials[mesh.material_id];

  const uint vertex_count = meshlet.packed_counts & 0xFFFFu;
  const uint triangle_count = meshlet.packed_counts >> 16u;
  SetMeshOutputCounts(vertex_count, triangle_count);
  for (uint vertex_idx = thread_idx; vertex_idx < vertex_count;
       vertex_idx += MESHLET2_TASK_GROUP_SIZE) {
    const uint source_vertex_idx = mesh.meshlet_vertices[meshlet.vertex_offset + vertex_idx];
    const Vertex source_vertex = mesh.vertices[source_vertex_idx];
    const float4 world_position =
        mul(float4x4(instance.transform, float4(0, 0, 0, 1)), float4(source_vertex.position, 1.0));
    MeshletVOut output_vertex;
    output_vertex.position = mul(g_root.view_proj, world_position);
    output_vertex.uv = source_vertex.uv;
    vertices[vertex_idx] = output_vertex;
  }

  for (uint triangle_idx = thread_idx; triangle_idx < triangle_count;
       triangle_idx += MESHLET2_TASK_GROUP_SIZE) {
    const uint packed = mesh.meshlet_triangles[meshlet.triangle_offset + triangle_idx].packed_indices;
    triangles[triangle_idx] = uint3(packed & 0xFFu, (packed >> 8u) & 0xFFu, (packed >> 16u) & 0xFFu);

    MeshletPOut output_primitive;
    output_primitive.material_idx = mesh.material_id;
    primitives[triangle_idx] = output_primitive;
  }
}

[shader("fragment")]
float4 fs_main(MeshletVOut input, nointerpolation MeshletPOut primitive_input) : SV_Target0 {
  const MaterialGPUData material = g_root.materials[primitive_input.material_idx];
  return sample_base_color(material.albedo_idx, input.uv);
}
