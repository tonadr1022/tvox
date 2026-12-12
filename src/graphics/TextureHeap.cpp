#include "TextureHeap.hpp"
#include "NoGraphicsAPI/NoGraphicsAPI.hpp"
#include "NoGraphicsAPI/types.h"
#include "NoGraphicsAPIUtility/upload_queue.hpp"
#include "core/Assert.hpp"
#include <NoGraphicsAPIUtility/texture_upload.hpp>
#include <algorithm>
#include <bit>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <format>
#include <memory>
#include <span>
#include <string>
#include <vector>
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image/stb_image.h"

namespace gfx {
void TextureHeap::init(gpu::Device* device, gpu::CommandBuffer* commands,
                       std::span<const gpu::TextureDesc> descriptions) {
  const auto alignment = gpu::get_device_caps(device).texture_heap_alignment;
  uint64 bytes = 0;
  for (const auto& desc : descriptions) {
    const auto size = gpu::get_texture_size_align(device, desc).size;
    FATAL_IF(!size, "Unsupported texture {}x{}", desc.extent.x, desc.extent.y);
    bytes += ((size + alignment - 1) / alignment) * alignment;
  }
  heap_ = gpu::create_texture_heap(device, bytes);
  FATAL_IF(!heap_.owner, "Cannot allocate {} byte texture heap", bytes);
  allocator_.emplace(device, heap_, static_cast<uint32>(descriptions.size()));
  for (const auto& desc : descriptions) {
    const auto placed = allocator_->allocate(desc);
    FATAL_IF(!placed.texture, "Cannot place {}x{} texture", desc.extent.x, desc.extent.y);
    textures_.push_back(placed);
    gpu::initialize_texture(commands, placed.texture);
  }
}
void TextureHeap::destroy() {
  if (!heap_.owner) {
    return;
  }
  for (auto& texture : textures_) {
    allocator_->free(texture);
  }
  textures_.clear();
  allocator_.reset();
  gpu::destroy_texture_heap(heap_);
  heap_ = {};
}

namespace {
gpu::TextureDesc make_sampled_texture_desc(uint32 width, uint32 height, uint32 mips) {
  return {.extent = {width, height, 1},
          .mip_levels = mips,
          .usage = gpu::TextureUsage::sampled | gpu::TextureUsage::transfer_destination};
}

// upload_texture copies pixels into staging before returning. The GPU reads staging
// asynchronously, so the CPU can overwrite the source with the next mip.
std::expected<void, std::string> upload_rgba_mip_chain(gpu::UploadQueue& uploads,
                                                       gpu::Texture* texture,
                                                       const gpu::TextureDesc& desc,
                                                       const std::filesystem::path& path) {
  int width{}, height{};
  const std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> pixels(
      stbi_load(path.c_str(), &width, &height, nullptr, 4), stbi_image_free);
  if (!pixels || width != desc.extent.x || height != desc.extent.y) {
    return std::unexpected(std::format("Cannot decode {}", path.string()));
  }
  auto* data = pixels.get();
  for (uint32 mip = 0; mip < desc.mip_levels; ++mip) {
    gpu::upload_texture(uploads, texture, desc, {data, static_cast<size_t>(width) * height * 4},
                        {.mip_level = mip});
    if (mip + 1 == desc.mip_levels) {
      break;
    }
    const int w = std::max(1, width / 2), h = std::max(1, height / 2);
    for (int y = 0; y < h; ++y) {
      const int top = y * height / h, bottom = (y + 1) * height / h;
      for (int x = 0; x < w; ++x) {
        const int left = x * width / w, right = (x + 1) * width / w;
        const int count = (bottom - top) * (right - left);
        for (int c = 0; c < 4; ++c) {
          int sum = 0;
          for (int j = top; j < bottom; ++j) {
            for (int i = left; i < right; ++i) {
              sum += data[(j * width + i) * 4 + c];
            }
          }
          data[(y * w + x) * 4 + c] = static_cast<byte>((sum + count / 2) / count);
        }
      }
    }
    width = w;
    height = h;
  }
  return {};
}
} // namespace

std::expected<void, std::string> SampledTextureHeap::initialize_and_upload(
    gpu::Device* device, gpu::CommandPool* pool, gpu::TimelinePoint& completion,
    gpu::UploadQueue& uploads, Image atlas, std::span<const std::filesystem::path> paths) {
  std::vector<gpu::TextureDesc> descriptions{
      make_sampled_texture_desc(atlas.width, atlas.height, 1)};
  for (const auto& path : paths) {
    int w{}, h{};
    if (!stbi_info(path.c_str(), &w, &h, nullptr)) {
      return std::unexpected(std::format("Cannot inspect {}", path.string()));
    }
    descriptions.push_back(
        make_sampled_texture_desc(w, h, std::bit_width(static_cast<uint32>(std::max(w, h)))));
  }
  const auto capacity = first_material + static_cast<uint32>(paths.size());
  descriptors = gpu::create_texture_descriptor_heap(device, capacity);
  samplers = gpu::create_sampler_descriptor_heap(device, 2);
  FATAL_IF(!descriptors || !samplers, "Descriptor heap allocation failed");
  gpu::write_sampler_descriptor(samplers, 0);
  gpu::write_sampler_descriptor(
      samplers, 1,
      {.address_u = gpu::AddressMode::clamp_to_edge, .address_v = gpu::AddressMode::clamp_to_edge});
  auto* commands = gpu::begin_commands(pool);
  images.init(device, commands, descriptions);
  gpu::end_commands(commands);
  ++completion.value;
  gpu::submit(device, {.commands = {commands}, .completion = completion});
  for (uint32 i = 0; i < descriptions.size(); ++i) {
    gpu::write_texture_descriptor(descriptors, font + i, images[i],
                                  gpu::TextureDescriptorType::sampled);
  }
  gpu::upload_texture(uploads, images[0], descriptions[0],
                      {atlas.rgba, static_cast<size_t>(atlas.width) * atlas.height * 4});
  for (size_t i = 0; i < paths.size(); ++i) {
    if (auto result = upload_rgba_mip_chain(uploads, images[i + 1], descriptions[i + 1], paths[i]);
        !result) {
      return result;
    }
  }
  return {};
}

void SampledTextureHeap::destroy() {
  gpu::destroy_texture_descriptor_heap(descriptors);
  gpu::destroy_sampler_descriptor_heap(samplers);
  images.destroy();
}
} // namespace gfx
