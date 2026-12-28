#include "math.slang"
#include "shader_base.h"
#include <NoGraphicsAPI/shader.slang>

#include "post_process_shared.h"

GPU_ROOT(PostProcessRoot, g_root)

struct VOut {
  float4 pos : SV_Position;
  float2 uv : TEXCOORD0;
};

[shader("vertex")]
VOut vs_main(uint vert_idx: SV_VertexID) {
  VOut o;
  o.uv = fullscreen_triangle_uv(vert_idx);
  o.pos = uv_to_clip(o.uv);
  o.pos.y = -o.pos.y;
  return o;
}

[shader("fragment")]
float4 fs_main(VOut input) : SV_Target0 {
  Texture2D<float4> tex = gpu_texture<Texture2D<float4>>(g_root.tex);
  return tex.Load(int3(int(input.pos.x), int(input.pos.y), 0));
}
