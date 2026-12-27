#include "TextureHeap.hpp"
#include "core/Assert.hpp"
#include <NoGraphicsAPIUtility/texture_upload.hpp>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <format>
#include <limits>
#include <utility>

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image/stb_image.h"

namespace gfx {
namespace {
constexpr uint64 placement_page_bytes = 64ull * 1024 * 1024;

bool has_usage(gpu::TextureUsage usage, gpu::TextureUsage flag) {
  return (std::to_underlying(usage) & std::to_underlying(flag)) != 0;
}

gpu::uint32x2 next_mip_extent(gpu::uint32x2 extent) {
  return {std::max(1u, extent.x / 2), std::max(1u, extent.y / 2)};
}

bool has_level_bytes(gpu::ByteSpan pixels, gpu::uint32x2 extent, gpu::TextureFormatInfo format) {
  const uint64 columns = (uint64{extent.x} + format.block_extent.x - 1) / format.block_extent.x;
  const uint64 rows = (uint64{extent.y} + format.block_extent.y - 1) / format.block_extent.y;
  const uint64 row_bytes = columns * format.bytes_per_block;
  return pixels.data && row_bytes <= pixels.size / rows && row_bytes * rows == pixels.size;
}

double srgb_to_linear(byte sample) {
  const double value = sample / 255.0;
  return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
}

byte linear_to_srgb(double value) {
  const double encoded =
      value <= 0.0031308 ? value * 12.92 : 1.055 * std::pow(value, 1.0 / 2.4) - 0.055;
  return static_cast<byte>(std::lround(encoded * 255.0));
}

std::vector<byte> downsample(gpu::ByteSpan source, gpu::uint32x2 extent, uint32 channels,
                             bool srgb) {
  const auto next = next_mip_extent(extent);
  std::vector<byte> pixels(size_t{next.x} * next.y * channels);
  for (uint32 y = 0; y < next.y; ++y) {
    const auto top = uint64{y} * extent.y / next.y;
    const auto bottom = uint64{y + 1} * extent.y / next.y;
    for (uint32 x = 0; x < next.x; ++x) {
      const auto left = uint64{x} * extent.x / next.x;
      const auto right = uint64{x + 1} * extent.x / next.x;
      const auto count = static_cast<double>((bottom - top) * (right - left));
      std::array<double, 4> sums{};
      for (auto row = top; row < bottom; ++row) {
        for (auto column = left; column < right; ++column) {
          const auto* texel = source.data + (row * extent.x + column) * channels;
          for (uint32 c = 0; c < channels; ++c) {
            sums[c] += srgb && c < 3 ? srgb_to_linear(texel[c]) : texel[c];
          }
        }
      }
      auto* output = pixels.data() + (size_t{y} * next.x + x) * channels;
      for (uint32 c = 0; c < channels; ++c) {
        const double mean = sums[c] / count;
        output[c] = srgb && c < 3 ? linear_to_srgb(mean) : static_cast<byte>(std::lround(mean));
      }
    }
  }
  return pixels;
}
} // namespace

Texture::Page::Page(gpu::Device* device, gpu::TextureHeap heap, uint32 capacity)
    : heap(heap), allocator(device, heap, capacity) {
}

Texture::Page::~Page() {
  ASSERT(live == 0);
  gpu::destroy_texture_heap(heap);
}

TextureDescriptor::TextureDescriptor(TextureDescriptorStore& store, uint32 index) noexcept
    : store_(&store), index_(index) {
}

TextureDescriptor::~TextureDescriptor() {
  if (store_) {
    store_->release_descriptor(index_);
  }
}

TextureDescriptor::TextureDescriptor(TextureDescriptor&& other) noexcept
    : store_(std::exchange(other.store_, nullptr)), index_(other.index_) {
}

TextureDescriptor& TextureDescriptor::operator=(TextureDescriptor&& other) noexcept {
  TextureDescriptor previous(std::move(other));
  std::swap(store_, previous.store_);
  std::swap(index_, previous.index_);
  return *this;
}

std::optional<uint32> TextureDescriptor::index() const {
  if (store_) {
    return index_;
  }
  return std::nullopt;
}

Texture::Texture(TextureStore& store, Page& page, gpu::PlacedTexture placement,
                 const gpu::TextureDesc& desc)
    : store_(&store), page_(&page), placement_(placement), usage_(desc.usage),
      mip_levels_(desc.mip_levels), layer_count_(desc.layer_count) {
}

Texture::~Texture() {
  if (placement_.texture) {
    sampled_descriptor_ = {};
    storage_descriptor_ = {};
    store_->release(page_, placement_);
  }
}

Texture::Texture(Texture&& other) noexcept
    : store_(other.store_), page_(other.page_), placement_(std::exchange(other.placement_, {})),
      usage_(other.usage_), mip_levels_(other.mip_levels_), layer_count_(other.layer_count_),
      sampled_descriptor_(std::move(other.sampled_descriptor_)),
      storage_descriptor_(std::move(other.storage_descriptor_)) {
}

Texture& Texture::operator=(Texture&& other) noexcept {
  Texture previous(std::move(other));
  std::swap(store_, previous.store_);
  std::swap(page_, previous.page_);
  std::swap(placement_, previous.placement_);
  std::swap(usage_, previous.usage_);
  std::swap(mip_levels_, previous.mip_levels_);
  std::swap(layer_count_, previous.layer_count_);
  std::swap(sampled_descriptor_, previous.sampled_descriptor_);
  std::swap(storage_descriptor_, previous.storage_descriptor_);
  return *this;
}

bool TextureDescriptorStore::init(gpu::Device* device, gpu::DeleteQueue& delete_queue,
                                  gpu::TimelineSemaphore* frame_timeline, uint32 initial_capacity) {
  device_ = device;
  delete_queue_ = &delete_queue;
  frame_timeline_ = frame_timeline;

  // Overwrite retired slots so the backend can release their image views before image destruction.
  const gpu::TextureDesc desc{};
  const auto requirements = gpu::get_texture_size_align(device_, desc);
  fallback_heap_ = gpu::create_texture_heap(device_, requirements.size);
  if (!fallback_heap_.owner) {
    return false;
  }
  fallback_ = gpu::create_texture(device_, desc, fallback_heap_, 0);
  if (!fallback_) {
    gpu::destroy_texture_heap(std::exchange(fallback_heap_, {}));
    return false;
  }
  reserve_descriptor_slots(initial_capacity, 0);
  return true;
}

void TextureDescriptorStore::shutdown() noexcept {
  ASSERT(free_slots_.size() == occupied_.size());
  gpu::destroy_texture_descriptor_heap(std::exchange(descriptors_, nullptr));
  gpu::destroy_texture(std::exchange(fallback_, nullptr));
  gpu::destroy_texture_heap(std::exchange(fallback_heap_, {}));
  occupied_.clear();
  free_slots_.clear();
}

void TextureDescriptorStore::reserve_descriptor_slots(uint32 additional, uint64 last_frame) {
  ASSERT(delete_queue_);
  delete_queue_->tick();
  if (free_slots_.size() >= additional) {
    return;
  }
  if (last_frame) {
    gpu::wait_timeline({.semaphore = frame_timeline_, .value = last_frame});
    delete_queue_->tick();
    if (free_slots_.size() >= additional) {
      return;
    }
  }
  const auto old_capacity = static_cast<uint32>(occupied_.size());
  const uint64 required = uint64{old_capacity} + additional - free_slots_.size();
  constexpr uint64 max_capacity = std::numeric_limits<uint32>::max();
  FATAL_IF(required > max_capacity, "Texture descriptor capacity overflow");
  const auto minimum = static_cast<uint32>(required);
  auto capacity =
      static_cast<uint32>(std::max(required, std::min(2 * uint64{old_capacity}, max_capacity)));
  occupied_.reserve(capacity);
  free_slots_.reserve(capacity);
  auto* heap = gpu::create_texture_descriptor_heap(device_, capacity);
  if (!heap && capacity != minimum) {
    capacity = minimum;
    heap = gpu::create_texture_descriptor_heap(device_, capacity);
  }
  FATAL_IF(!heap, "Cannot allocate {} texture descriptors", capacity);
  for (uint32 index = 0; index < old_capacity; ++index) {
    if (occupied_[index]) {
      gpu::copy_texture_descriptors(descriptors_, index, heap, index, 1);
    }
  }
  gpu::destroy_texture_descriptor_heap(std::exchange(descriptors_, heap));
  occupied_.resize(capacity);
  for (auto index = capacity; index > old_capacity; --index) {
    free_slots_.push_back(index - 1);
  }
}

void TextureDescriptorStore::bind_descriptor_heap(gpu::CommandBuffer* commands) const {
  gpu::set_texture_descriptor_heap(commands, descriptors_);
}

TextureStore::TextureStore(gpu::Device* device, TextureDescriptorStore& descriptors,
                           gpu::DeleteQueue& delete_queue) noexcept
    : device_(device), descriptors_(descriptors), delete_queue_(delete_queue) {
}

void TextureStore::shutdown() noexcept {
  ASSERT(pages_.empty());
}

Texture TextureStore::place(const gpu::TextureDesc& desc) {
  const auto alignment = gpu::get_device_caps(device_).texture_heap_alignment;
  const auto requirements = gpu::get_texture_size_align(device_, desc);
  const auto units =
      alignment ? requirements.size / alignment + (requirements.size % alignment != 0) : 0;
  if (!units || !requirements.align || alignment % requirements.align != 0 ||
      units > std::numeric_limits<uint32>::max() ||
      units > std::numeric_limits<uint64>::max() / alignment) {
    FATAL_IF(true, "Unsupported texture placement for {}x{}", desc.extent.x, desc.extent.y);
  }
  for (auto& page : pages_) {
    if (auto placement = page.allocator.allocate(desc); placement.texture) {
      ++page.live;
      return {*this, page, placement, desc};
    }
  }
  const auto page_units = std::max(units, placement_page_bytes / alignment);
  const auto heap = gpu::create_texture_heap(device_, page_units * alignment);
  FATAL_IF(!heap.owner, "Cannot allocate a {} byte texture heap", page_units * alignment);
  const auto capacity = static_cast<uint32>(
      std::min<uint64>(page_units, gpu::HeapAllocator::maximum_allocation_count));
  const auto page = pages_.emplace(pages_.end(), device_, heap, capacity);
  auto placement = page->allocator.allocate(desc);
  FATAL_IF(!placement.texture, "Cannot place texture {}x{}", desc.extent.x, desc.extent.y);
  ++page->live;
  return Texture{*this, *page, placement, desc};
}

Texture TextureStore::create(const gpu::TextureDesc& desc) {
  auto texture = place(desc);
  if (has_usage(desc.usage, gpu::TextureUsage::sampled)) {
    auto sampled = descriptors_.create(texture, gpu::TextureDescriptorType::sampled);
    FATAL_IF(!sampled, "Cannot create sampled descriptor for texture {}x{}", desc.extent.x,
             desc.extent.y);
    texture.sampled_descriptor_ = std::move(*sampled);
  }
  if (has_usage(desc.usage, gpu::TextureUsage::storage)) {
    auto storage = descriptors_.create(texture, gpu::TextureDescriptorType::storage);
    FATAL_IF(!storage, "Cannot create storage descriptor for texture {}x{}", desc.extent.x,
             desc.extent.y);
    texture.storage_descriptor_ = std::move(*storage);
  }
  return texture;
}

std::expected<TextureDescriptor, std::string>
TextureDescriptorStore::create(const Texture& texture, gpu::TextureDescriptorType type,
                               const gpu::TextureDescriptorDesc& view) {
  const bool storage = type == gpu::TextureDescriptorType::storage;
  const auto usage = storage ? gpu::TextureUsage::storage : gpu::TextureUsage::sampled;
  if (!texture.native() || &texture.store_->descriptors_ != this) {
    return std::unexpected("Texture does not belong to this descriptor store");
  }
  if (!has_usage(texture.usage_, usage)) {
    return std::unexpected("Texture does not have the requested descriptor usage");
  }
  auto subresources = view;
  if (storage && !subresources.mip_count) {
    subresources.mip_count = 1;
  }
  if (view.base_mip >= texture.mip_levels_ ||
      subresources.mip_count > texture.mip_levels_ - view.base_mip ||
      (storage && subresources.mip_count != 1)) {
    return std::unexpected("Invalid texture descriptor mip range");
  }
  if (view.base_layer >= texture.layer_count_ ||
      view.layer_count > texture.layer_count_ - view.base_layer) {
    return std::unexpected("Invalid texture descriptor layer range");
  }
  if (free_slots_.empty()) {
    return std::unexpected("Texture descriptor heap is full");
  }

  const auto index = free_slots_.back();
  free_slots_.pop_back();
  occupied_[index] = true;
  gpu::write_texture_descriptor(descriptors_, index, texture.native(), type, subresources);
  return TextureDescriptor(*this, index);
}

void TextureDescriptorStore::retire(TextureDescriptor&& descriptor, uint64 last_use) noexcept {
  if (!descriptor.store_) {
    return;
  }
  ASSERT(descriptor.store_ == this);
  delete_queue_->defer(last_use,
                       [this, index = descriptor.index_]() noexcept { release_descriptor(index); });
  descriptor.store_ = nullptr;
}

void TextureDescriptorStore::release_descriptor(uint32 index) noexcept {
  ASSERT(index < occupied_.size() && occupied_[index]);
  gpu::write_texture_descriptor(descriptors_, index, fallback_,
                                gpu::TextureDescriptorType::sampled);
  occupied_[index] = false;
  free_slots_.push_back(index);
}

void TextureStore::retire(Texture&& texture, uint64 last_use, gpu::RenderView* view) noexcept {
  ASSERT(texture.store_ == this && texture.native());
  const auto sampled = texture.sampled_descriptor_.index();
  const auto storage = texture.storage_descriptor_.index();
  delete_queue_.defer(last_use, [this, page = texture.page_, placement = texture.placement_,
                                 sampled, storage, view]() noexcept {
    gpu::destroy_render_view(view);
    if (sampled) {
      descriptors_.release_descriptor(*sampled);
    }
    if (storage) {
      descriptors_.release_descriptor(*storage);
    }
    release(page, placement);
  });
  texture.placement_ = {};
  texture.sampled_descriptor_.store_ = nullptr;
  texture.storage_descriptor_.store_ = nullptr;
}

void TextureStore::release(Texture::Page* page, gpu::PlacedTexture placement) noexcept {
  page->allocator.free(placement);
  if (--page->live == 0) {
    pages_.remove_if([page](const Texture::Page& candidate) { return &candidate == page; });
  }
}

TextureUploadBatch::TextureUploadBatch(TextureStore& store, gpu::UploadQueue& uploads)
    : store_(store), uploads_(uploads) {
  FATAL_IF(!uploads_.valid(), "uploads not valid");
  pool_ = gpu::create_command_pool(store_.device_);
  completion_.semaphore = gpu::create_timeline_semaphore(store_.device_);
}

TextureUploadBatch::~TextureUploadBatch() {
  wait();
  gpu::destroy_command_pool(pool_);
  gpu::destroy_timeline_semaphore(completion_.semaphore);
}

void TextureUploadBatch::initialize(const Texture& texture) noexcept {
  ASSERT(pool_);
  ASSERT(completion_.semaphore);
  auto* commands = gpu::begin_commands(pool_);
  gpu::initialize_texture(commands, texture.native());
  gpu::end_commands(commands);
  ++completion_.value;
  gpu::submit(store_.device_, {.commands = {commands}, .completion = completion_});
}

void TextureUploadBatch::wait() noexcept {
  if (uploads_.valid()) {
    uploads_.wait();
  }
  if (completion_.value) {
    gpu::wait_timeline(completion_);
    gpu::reset_command_pool(pool_);
  }
}

Texture TextureUploadBatch::upload(ImageView image, MipGeneration mipmaps) {
  const auto format = gpu::get_texture_format_info(image.format);
  FATAL_IF(!image.extent.x || !image.extent.y || !format.bytes_per_block ||
               (format.depth && format.stencil) ||
               format.bytes_per_block > uploads_.stats().capacity,
           "Invalid or unsupported texture upload extent or format");
  const auto max_levels = std::bit_width(std::max(image.extent.x, image.extent.y));
  FATAL_IF(image.additional_mips.size() >= static_cast<size_t>(max_levels),
           ("Too many texture mip levels for the image extent"));
  FATAL_IF(!has_level_bytes(image.pixels, image.extent, format),
           "Texture level zero has the wrong byte count");

  auto extent = image.extent;
  for (const auto level : image.additional_mips) {
    extent = next_mip_extent(extent);
    FATAL_IF(!has_level_bytes(level, extent, format),
             "A supplied texture mip has the wrong byte count");
  }

  std::vector<std::vector<byte>> generated;
  std::vector<gpu::ByteSpan> levels{image.pixels};
  if (mipmaps == MipGeneration::FullChain) {
    FATAL_IF(!image.additional_mips.empty(),
             "Cannot generate mipmaps when additional mips are supplied");
    FATAL_IF(image.format != gpu::Format::r8_unorm && image.format != gpu::Format::rgba8_unorm &&
                 image.format != gpu::Format::rgba8_srgb,
             "CPU mip generation requires R8 UNORM, RGBA8 UNORM, or RGBA8 sRGB");
    generated.reserve(max_levels - 1);
    levels.reserve(max_levels);
    for (uint32 mip = 1; mip < max_levels; ++mip) {
      const auto& pixels = generated.emplace_back(downsample(
          levels.back(), extent, format.bytes_per_block, image.format == gpu::Format::rgba8_srgb));
      levels.emplace_back(pixels.data(), pixels.size());
      extent = next_mip_extent(extent);
    }
  } else {
    levels.insert(levels.end(), image.additional_mips.begin(), image.additional_mips.end());
  }

  const gpu::TextureDesc desc{.extent = {image.extent.x, image.extent.y, 1},
                              .mip_levels = static_cast<uint32>(levels.size()),
                              .format = image.format,
                              .usage = gpu::TextureUsage::sampled |
                                       gpu::TextureUsage::transfer_destination};
  auto texture = store_.create(desc);
  initialize(texture);
  for (uint32 mip = 0; mip < desc.mip_levels; ++mip) {
    gpu::upload_texture(uploads_, texture.native(), desc, levels[mip], {.mip_level = mip});
  }
  return texture;
}

std::expected<Texture, std::string> TextureUploadBatch::upload(const std::filesystem::path& path,
                                                               ImageFileOptions options) {
  int width{}, height{};
  const auto filename = path.string();
  std::unique_ptr<void, decltype(&stbi_image_free)> pixels(nullptr, stbi_image_free);
  const bool hdr = stbi_is_hdr(filename.c_str()) != 0;
  switch (options.format) {
  case gpu::Format::r8_unorm:
  case gpu::Format::rgba8_unorm:
  case gpu::Format::rgba8_srgb:
    if (!hdr) {
      pixels.reset(stbi_load(filename.c_str(), &width, &height, nullptr,
                             options.format == gpu::Format::r8_unorm ? STBI_grey : STBI_rgb_alpha));
    }
    break;
  case gpu::Format::rgba16_unorm:
    if (!hdr) {
      pixels.reset(stbi_load_16(filename.c_str(), &width, &height, nullptr, STBI_rgb_alpha));
    }
    break;
  case gpu::Format::rgba32_float:
    if (hdr) {
      pixels.reset(stbi_loadf(filename.c_str(), &width, &height, nullptr, STBI_rgb_alpha));
    }
    break;
  default:
    return std::unexpected(std::format("{}: unsupported file decode format", filename));
  }
  if (!pixels || width <= 0 || height <= 0) {
    return std::unexpected(
        std::format("{}: cannot decode image in the requested format", filename));
  }
  const auto pixel_size = gpu::get_texture_format_info(options.format).bytes_per_block;
  const auto row_bytes = size_t{static_cast<uint32>(width)} * pixel_size;
  if (static_cast<size_t>(height) > std::numeric_limits<size_t>::max() / row_bytes) {
    return std::unexpected(std::format("{}: decoded image is too large", filename));
  }
  return upload({.extent = {static_cast<uint32>(width), static_cast<uint32>(height)},
                 .format = options.format,
                 .pixels = {pixels.get(), row_bytes * static_cast<size_t>(height)}},
                options.mipmaps);
}

} // namespace gfx
