#pragma once

#include <NoGraphicsAPIUtility/delete_queue.hpp>
#include <NoGraphicsAPIUtility/texture_allocator.hpp>
#include <NoGraphicsAPIUtility/upload_queue.hpp>
#include <expected>
#include <filesystem>
#include <list>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace gfx {
class TextureStore;
class TextureDescriptorStore;

class TextureDescriptor {
public:
  TextureDescriptor() = default;
  // Retire descriptors that may still be in use before releasing the handle.
  ~TextureDescriptor();
  TextureDescriptor(TextureDescriptor&& other) noexcept;
  TextureDescriptor& operator=(TextureDescriptor&& other) noexcept;
  TextureDescriptor(const TextureDescriptor&) = delete;
  TextureDescriptor& operator=(const TextureDescriptor&) = delete;

  std::optional<uint32> index() const;

private:
  friend class TextureDescriptorStore;
  friend class TextureStore;
  TextureDescriptor(TextureDescriptorStore& store, uint32 index) noexcept;

  TextureDescriptorStore* store_{};
  uint32 index_{};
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
  std::optional<uint32> sampled_index() const {
    return sampled_descriptor_.index();
  }
  // The default storage descriptor selects mip zero.
  std::optional<uint32> storage_index() const {
    return storage_descriptor_.index();
  }

private:
  friend class TextureStore;
  friend class TextureDescriptorStore;
  struct Page {
    Page(gpu::Device* device, gpu::TextureHeap heap, uint32 capacity);
    ~Page();

    gpu::TextureHeap heap;
    gpu::TextureAllocator allocator;
    uint32 live{};
  };

  Texture(TextureStore& store, Page& page, gpu::PlacedTexture placement,
          const gpu::TextureDesc& desc);

  TextureStore* store_{};
  Page* page_{};
  gpu::PlacedTexture placement_{};
  gpu::TextureUsage usage_{};
  uint32 mip_levels_{};
  uint32 layer_count_{};
  TextureDescriptor sampled_descriptor_;
  TextureDescriptor storage_descriptor_;
};

class TextureDescriptorStore {
public:
  TextureDescriptorStore() = default;
  TextureDescriptorStore(const TextureDescriptorStore&) = delete;
  TextureDescriptorStore& operator=(const TextureDescriptorStore&) = delete;

  bool init(gpu::Device* device, gpu::DeleteQueue& delete_queue,
            gpu::TimelineSemaphore* frame_timeline, uint32 initial_capacity);
  // The device must be idle and all live descriptors released.
  void shutdown() noexcept;
  // Reserve free slots at a frame boundary. last_frame covers all submissions using the heap.
  void reserve_descriptor_slots(uint32 additional, uint64 last_frame);
  void bind_descriptor_heap(gpu::CommandBuffer* commands) const;

  // The texture must outlive the descriptor. A zero mip count selects one mip for storage.
  std::expected<TextureDescriptor, std::string> create(const Texture& texture,
                                                       gpu::TextureDescriptorType type,
                                                       const gpu::TextureDescriptorDesc& view = {});
  void retire(TextureDescriptor&& descriptor, uint64 last_use) noexcept;

private:
  friend class TextureDescriptor;
  friend class TextureStore;
  void release_descriptor(uint32 index) noexcept;

  gpu::Device* device_{};
  gpu::DeleteQueue* delete_queue_{};
  gpu::TimelineSemaphore* frame_timeline_{};
  gpu::TextureDescriptorHeap* descriptors_{};
  gpu::TextureHeap fallback_heap_{};
  gpu::Texture* fallback_{};
  std::vector<bool> occupied_;
  std::vector<uint32> free_slots_;
};

class TextureStore {
public:
  TextureStore(gpu::Device* device, TextureDescriptorStore& descriptors,
               gpu::DeleteQueue& delete_queue) noexcept;
  TextureStore(const TextureStore&) = delete;
  TextureStore& operator=(const TextureStore&) = delete;

  // The device must be idle and all live Texture owners released.
  void shutdown() noexcept;

  Texture create(const gpu::TextureDesc& desc);

  // Transfers ownership of the optional view as well as the texture.
  void retire(Texture&& texture, uint64 last_use, gpu::RenderView* view = nullptr) noexcept;

private:
  friend class Texture;
  friend class TextureDescriptorStore;
  friend class TextureUploadBatch;
  Texture place(const gpu::TextureDesc& desc);
  void release(Texture::Page* page, gpu::PlacedTexture placement) noexcept;

  gpu::Device* device_{};
  TextureDescriptorStore& descriptors_;
  gpu::DeleteQueue& delete_queue_;
  std::list<Texture::Page> pages_;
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

  Texture upload(ImageView image, MipGeneration mipmaps = MipGeneration::None);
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
