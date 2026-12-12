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
  output.position = float4(pixel_position.x / g_root.framebuffer_size.x * 2.0 - 1.0,
                           pixel_position.y / g_root.framebuffer_size.y * 2.0 - 1.0, 0.0, 1.0);
  output.uv = vertex.uv;
  output.color = float4(
      float(vertex.color & 0xFF) / 255.0, float((vertex.color >> 8) & 0xFF) / 255.0,
      float((vertex.color >> 16) & 0xFF) / 255.0, float((vertex.color >> 24) & 0xFF) / 255.0);
  return output;
}

[shader("fragment")]
float4 fs_main(ImGuiVOut input) : SV_Target0 {
  Texture2D<float4> font = gpu_texture<Texture2D<float4>>(g_root.texture_idx);
  SamplerState sampler = gpu_sampler(1);
  return input.color * font.Sample(sampler, input.uv);
}
