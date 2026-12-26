#pragma once

#include <NoGraphicsAPIUtility/delete_queue.hpp>
#include <NoGraphicsAPIUtility/texture_allocator.hpp>
#include <NoGraphicsAPIUtility/upload_queue.hpp>
#include <expected>
#include <filesystem>
#include <limits>
#include <list>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace gfx {
class TextureStore;

enum class TextureMipViews { None, SampledAndStorage };

struct TextureMipView {
  uint32 sampled;
  uint32 storage;
};

class Texture {
public:
  Texture() = default;
  // Transfer in-flight render resources to TextureStore::retire before releasing the owner.
  ~Texture();
  Texture(Texture&& other) noexcept;
  Texture& operator=(Texture&& other) noexcept;
  Texture(const Texture&) = delete;
  Texture& operator=(const Texture&) = delete;

  gpu::Texture* native() const {
    return placement_.texture;
  }
  std::optional<uint32> sampled_index() const;
  std::span<const TextureMipView> mip_views() const {
    return {mip_views_.get(), mip_view_count_};
  }

private:
  friend class TextureStore;
  struct Page {
    Page(gpu::Device* device, gpu::TextureHeap heap, uint32 capacity);
    ~Page();

    gpu::TextureHeap heap;
    gpu::TextureAllocator allocator;
    uint32 live{};
  };

  static constexpr uint32 no_binding = std::numeric_limits<uint32>::max();
  Texture(TextureStore* store, Page* page, gpu::PlacedTexture placement);

  TextureStore* store_{};
  Page* page_{};
  gpu::PlacedTexture placement_{};
  uint32 binding_ = no_binding;
  std::unique_ptr<TextureMipView[]> mip_views_;
  uint32 mip_view_count_{};
};

class TextureDescriptorStore {};

class TextureStore {
public:
  std::expected<void, std::string> init(gpu::Device* device, gpu::DeleteQueue* delete_queue,
                                        gpu::TimelineSemaphore* frame_timeline,
                                        uint32 initial_sampled_capacity);
  // The device must be idle and all live Texture owners released.
  void shutdown() noexcept;

  // Reserve free slots at a frame boundary. last_frame covers all submissions using the heap.
  void reserve_descriptor_slots(uint32 additional, uint64 last_frame);
  std::expected<Texture, std::string> create(const gpu::TextureDesc& desc,
                                             TextureMipViews mip_views = TextureMipViews::None);
  void bind_descriptor_heap(gpu::CommandBuffer* commands) const;
  // Transfers ownership of the optional view as well as the texture.
  void retire(Texture&& texture, uint64 last_use, gpu::RenderView* view = nullptr) noexcept;

private:
  friend class Texture;
  friend class TextureUploadBatch;
  std::expected<Texture, std::string> place(const gpu::TextureDesc& desc);
  uint32 allocate_descriptor(const gpu::Texture* texture, gpu::TextureDescriptorType type,
                             const gpu::TextureDescriptorDesc& view = {});
  void release_descriptor(uint32 binding) noexcept;
  void release(Texture::Page* page, gpu::PlacedTexture placement, uint32 binding,
               std::span<const TextureMipView> mip_views) noexcept;

  gpu::Device* device_{};
  gpu::TimelineSemaphore* frame_timeline_{};
  gpu::TextureDescriptorHeap* descriptors_{};
  std::vector<bool> occupied_;
  std::vector<uint32> free_slots_;
  std::list<Texture::Page> pages_;
  Texture fallback_;
  gpu::DeleteQueue* delete_queue_{};
};

enum class MipGeneration { None, FullChain };

struct ImageView {
  gpu::uint32x2 extent;
  gpu::Format format;
  gpu::ByteSpan pixels;
  std::span<const gpu::ByteSpan> additional_mips;
};

struct ImageFileOptions {
  gpu::Format format;
  MipGeneration mipmaps = MipGeneration::None;
};

class TextureUploadBatch {
public:
  // The staging queue must use queue zero. Wait before releasing uploaded textures.
  TextureUploadBatch(TextureStore& store, gpu::UploadQueue& uploads);
  ~TextureUploadBatch();
  TextureUploadBatch(const TextureUploadBatch&) = delete;
  TextureUploadBatch& operator=(const TextureUploadBatch&) = delete;

  std::expected<Texture, std::string> upload(ImageView image,
                                             MipGeneration mipmaps = MipGeneration::None);
  std::expected<Texture, std::string> upload(const std::filesystem::path& path,
                                             ImageFileOptions options);
  void wait() noexcept;

private:
  friend class TextureStore;
  void initialize(const Texture& texture) noexcept;

  TextureStore& store_;
  gpu::UploadQueue& uploads_;
  gpu::CommandPool* pool_{};
  gpu::TimelinePoint completion_{};
};
} // namespace gfx
