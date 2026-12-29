#include "meshlet_draw_shared.h"
#include "NoGraphicsAPI/shader.slang"
#include "math.slang"
#include "material.slang"

GPU_ROOT(DrawVisibleMeshletsRoot, g_root);

struct MeshletPrimitiveOutput {
  nointerpolation uint32 material_index : TEXCOORD2;
};

struct MeshletVertexOutput {
  float4 position : SV_Position;
  float2 uv : TEXCOORD0;
};

[outputtopology("triangle")]
[shader("mesh")]
[numthreads(MESHLET_DRAW_THREADS, 1, 1)]
void ms_emit_meshlet(uint thread_idx: SV_GroupThreadID, uint2 group: SV_GroupID,
               out vertices MeshletVertexOutput vertices[MESHLET_MAX_VERTICES],
               out indices uint3 triangles[MESHLET_MAX_TRIANGLES],
               out primitives MeshletPrimitiveOutput primitives[MESHLET_MAX_TRIANGLES]) {
  const uint draw_index = g_root.first_visible_meshlet_index + grid_index(group, MESHLET_DISPATCH_GRID_WIDTH);
  if (draw_index >= g_root.counts->meshlet_count.load()) {
    SetMeshOutputCounts(0, 0);
    return;
  }
  const MeshletInstanceRef meshlet_ref = g_root.visible_meshlets[draw_index];
  const uint32 meshlet_index = meshlet_ref.meshlet_index;
  const InstanceGPUData instance = g_root.instances[meshlet_ref.instance_id];
  const MeshGPUData mesh = g_root.meshes[instance.mesh_id];
  const MeshletGPUData meshlet = mesh.meshlets[meshlet_index];
  const uint vertex_count = meshlet.packed_counts & 0xFFFFu;
  const uint triangle_count = meshlet.packed_counts >> 16u;
  SetMeshOutputCounts(vertex_count, triangle_count);
  for (uint vertex_idx = thread_idx; vertex_idx < vertex_count;
       vertex_idx += MESHLET_DRAW_THREADS) {
    const uint source_vertex_idx = mesh.meshlet_vertices[meshlet.vertex_offset + vertex_idx];
    const Vertex source_vertex = mesh.vertices[source_vertex_idx];
    MeshletVertexOutput output_vertex;
    const float3 world_position = transform_point(instance, source_vertex.position);
    output_vertex.position = mul(g_root.view_proj, float4(world_position, 1.0));
    output_vertex.uv = source_vertex.uv;
    vertices[vertex_idx] = output_vertex;
  }

  for (uint triangle_idx = thread_idx; triangle_idx < triangle_count;
       triangle_idx += MESHLET_DRAW_THREADS) {
    const uint packed = mesh.meshlet_triangles[meshlet.triangle_offset + triangle_idx].packed_indices;
    triangles[triangle_idx] = uint3(packed & 0xFFu, (packed >> 8u) & 0xFFu, (packed >> 16u) & 0xFFu);

    MeshletPrimitiveOutput output_primitive;
    output_primitive.material_index = mesh.material_id;
    primitives[triangle_idx] = output_primitive;
  }
}

[shader("fragment")]
float4 fs_shade_meshlet(MeshletVertexOutput input, nointerpolation MeshletPrimitiveOutput primitive_input) : SV_Target0 {
  const MaterialGPUData material = g_root.materials[primitive_input.material_index];
  return sample_base_color(material.albedo_idx, input.uv);
}
