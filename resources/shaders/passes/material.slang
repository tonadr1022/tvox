#pragma once
#include "NoGraphicsAPI/shader.slang"

float4 sample_base_color(uint texture_index, float2 uv) {
  Texture2D<float4> texture = gpu_texture<Texture2D<float4>>(gpu_nonuniform_index(texture_index));
  return texture.Sample(gpu_sampler(0), uv);
}
