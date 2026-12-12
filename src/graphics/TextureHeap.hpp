#pragma once
#include <NoGraphicsAPIUtility/texture_allocator.hpp>
#include <NoGraphicsAPIUtility/upload_queue.hpp>
#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace gfx {
// Textures sharing a lifetime occupy a single placement heap.
class TextureHeap {
public:
  void init(gpu::Device* device, gpu::CommandBuffer* commands,
            std::span<const gpu::TextureDesc> descriptions);
  void destroy();
  gpu::Texture* operator[](size_t index) const {
    return textures_.at(index).texture;
  }

private:
  gpu::TextureHeap heap_{};
  std::optional<gpu::TextureAllocator> allocator_;
  std::vector<gpu::PlacedTexture> textures_;
};

struct Image {
  const byte* rgba;
  uint32 width;
  uint32 height;
};

struct SampledTextureHeap {
  static constexpr uint32 scene_color = 0;
  static constexpr uint32 font = 1;
  static constexpr uint32 first_material = 2;
  TextureHeap images;
  gpu::TextureDescriptorHeap* descriptors{};
  gpu::SamplerDescriptorHeap* samplers{};

  std::expected<void, std::string>
  initialize_and_upload(gpu::Device* device, gpu::CommandPool* pool, gpu::TimelinePoint& completion,
                        gpu::UploadQueue& uploads, Image atlas,
                        std::span<const std::filesystem::path> paths);
  void destroy();
};
} // namespace gfx
