#include "math.slang"
#include "imgui_shared.h"
#include "NoGraphicsAPI/shader.slang"

GPU_ROOT(ImGuiRoot, g_root)

struct ImGuiVOut {
  float4 position : SV_Position;
  float2 uv : TEXCOORD0;
  float4 color : COLOR0;
};

[shader("vertex")]
ImGuiVOut vs_main(uint vertex_id: SV_VertexID) {
  const ImGuiGPUVertex vertex = g_root.vertices[vertex_id];
  const float2 pixel_position = (vertex.position - g_root.display_pos) * g_root.framebuffer_scale;
  ImGuiVOut output;
  output.position = uv_to_clip(pixel_position / g_root.framebuffer_size);
  output.uv = vertex.uv;
  output.color = unpack_rgba8(vertex.color);
  return output;
}

[shader("fragment")]
float4 fs_main(ImGuiVOut input) : SV_Target0 {
  Texture2D<float4> font = gpu_texture<Texture2D<float4>>(g_root.texture_idx);
  SamplerState sampler = gpu_sampler(1);
  return input.color * font.Sample(sampler, input.uv);
}
