#include "meshlet_pass_shared.h"
#include "material.slang"

GPU_ROOT(MeshletPassRoot, g_root)

struct MeshletVOut {
  float4 position : SV_Position;
  float2 uv : TEXCOORD0;
  nointerpolation uint32 albedo_idx : TEXCOORD1;
};

struct MeshletPOut {
  nointerpolation uint32 material_idx : TEXCOORD2;
};

groupshared uint s_visible_count;
groupshared MeshletTaskPayload s_payload;

[shader("amplification")]
[numthreads(MESHLET_TASK_GROUP_SIZE, 1, 1)]
void task_main(uint thread_idx: SV_GroupThreadID, uint group_idx: SV_GroupID) {
  if (thread_idx == 0) {
    s_visible_count = 0;
  }
  GroupMemoryBarrierWithGroupSync();

  const uint candidate_idx = group_idx * MESHLET_TASK_GROUP_SIZE + thread_idx;
  if (candidate_idx < g_root.candidate_count) {
    const MeshletCandidate candidate = g_root.candidates[candidate_idx];
    const MeshletGPUData meshlet = g_root.meshlets[candidate.meshlet_id];
    const InstanceGPUData instance = g_root.instances[candidate.instance_id];
    float4x4 instance_transform = float4x4(instance.transform, float4(0, 0, 0, 1));
    const float3 center = mul(instance_transform, float4(meshlet.center_radius.xyz, 1.0)).xyz;
    const float3 axis_x = mul(instance_transform, float4(1.0, 0.0, 0.0, 0.0)).xyz;
    const float3 axis_y = mul(instance_transform, float4(0.0, 1.0, 0.0, 0.0)).xyz;
    const float3 axis_z = mul(instance_transform, float4(0.0, 0.0, 1.0, 0.0)).xyz;
    const float radius =
        meshlet.center_radius.w * max(length(axis_x), max(length(axis_y), length(axis_z)));

    bool visible = true;
    for (uint plane_idx = 0; plane_idx < 6; ++plane_idx) {
      const float4 plane = g_root.frustum_planes[plane_idx];
      visible = visible && dot(plane.xyz, center) + plane.w >= -radius;
    }

    if (visible) {
      uint compacted_idx;
      InterlockedAdd(s_visible_count, 1, compacted_idx);
      s_payload.candidate_ids[compacted_idx] = candidate_idx;
    }
  }

  GroupMemoryBarrierWithGroupSync();
  if (thread_idx == 0 && s_visible_count > 0) {
    DispatchMesh(s_visible_count, 1, 1, s_payload);
  }
}

[outputtopology("triangle")]
[shader("mesh")]
[numthreads(MESHLET_TASK_GROUP_SIZE, 1, 1)]
void mesh_main(uint thread_idx: SV_GroupThreadID, uint group_idx: SV_GroupID,
               in payload MeshletTaskPayload payload,
               out vertices MeshletVOut vertices[MESHLET_MAX_VERTICES],
               out indices uint3 triangles[MESHLET_MAX_TRIANGLES],
               out primitives MeshletPOut primitives[MESHLET_MAX_TRIANGLES]) {
  const uint candidate_idx = payload.candidate_ids[group_idx];
  const MeshletCandidate candidate = g_root.candidates[candidate_idx];
  const MeshletGPUData meshlet = g_root.meshlets[candidate.meshlet_id];
  const InstanceGPUData instance = g_root.instances[candidate.instance_id];
  const MeshGPUData mesh = g_root.meshes[instance.mesh_id];
  const MaterialGPUData material = g_root.materials[mesh.material_id];

  SetMeshOutputCounts(meshlet.vertex_count, meshlet.triangle_count);
  for (uint vertex_idx = thread_idx; vertex_idx < meshlet.vertex_count;
       vertex_idx += MESHLET_TASK_GROUP_SIZE) {
    const uint source_vertex_idx = g_root.meshlet_vertices[meshlet.vertex_offset + vertex_idx];
    const Vertex source_vertex = g_root.vertices[source_vertex_idx];
    const float4 world_position =
        mul(float4x4(instance.transform, float4(0, 0, 0, 1)), float4(source_vertex.position, 1.0));
    MeshletVOut output_vertex;
    output_vertex.position = mul(g_root.view_proj, world_position);
    output_vertex.uv = source_vertex.uv;
    output_vertex.albedo_idx = material.normal_idx;
    vertices[vertex_idx] = output_vertex;
  }

  for (uint triangle_idx = thread_idx; triangle_idx < meshlet.triangle_count;
       triangle_idx += MESHLET_TASK_GROUP_SIZE) {
    const MeshletTriangle triangle =
        g_root.meshlet_triangles[meshlet.triangle_offset + triangle_idx];
    triangles[triangle_idx] = uint3(triangle.x, triangle.y, triangle.z);
    MeshletPOut output_primitive;
    output_primitive.material_idx = mesh.material_id;
    primitives[triangle_idx] = output_primitive;
  }
}

[shader("fragment")]
float4 fs_main(MeshletVOut input, nointerpolation MeshletPOut primitive_input) : SV_Target0 {
  const MaterialGPUData material = g_root.materials[primitive_input.material_idx];
  float4 base_color = sample_base_color(material.albedo_idx, input.uv);
  // float3 normal = sample_base_color(material.normal_idx, input.uv).xyz;
  return base_color;
}
