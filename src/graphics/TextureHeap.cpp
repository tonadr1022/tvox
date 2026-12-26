#include "TextureHeap.hpp"
#include "core/Assert.hpp"
#include <NoGraphicsAPIUtility/texture_upload.hpp>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <format>
#include <memory>
#include <utility>

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image/stb_image.h"

namespace gfx {
namespace {
constexpr uint64 placement_page_bytes = 64ull * 1024 * 1024;
constexpr auto upload_usage = gpu::TextureUsage::sampled | gpu::TextureUsage::transfer_destination;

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

Texture::Texture(TextureStore* store, Page* page, gpu::PlacedTexture placement)
    : store_(store), page_(page), placement_(placement) {
}

Texture::~Texture() {
  if (placement_.texture) {
    store_->release(page_, placement_, binding_, mip_views());
  }
}

Texture::Texture(Texture&& other) noexcept {
  std::swap(store_, other.store_);
  std::swap(page_, other.page_);
  std::swap(placement_, other.placement_);
  std::swap(binding_, other.binding_);
  std::swap(mip_views_, other.mip_views_);
  std::swap(mip_view_count_, other.mip_view_count_);
}

Texture& Texture::operator=(Texture&& other) noexcept {
  Texture previous(std::move(other));
  std::swap(store_, previous.store_);
  std::swap(page_, previous.page_);
  std::swap(placement_, previous.placement_);
  std::swap(binding_, previous.binding_);
  std::swap(mip_views_, previous.mip_views_);
  std::swap(mip_view_count_, previous.mip_view_count_);
  return *this;
}

std::optional<uint32> Texture::sampled_index() const {
  if (binding_ == no_binding) {
    return std::nullopt;
  }
  return binding_;
}

std::expected<void, std::string> TextureStore::init(gpu::Device* device,
                                                    gpu::DeleteQueue* delete_queue,
                                                    gpu::TimelineSemaphore* frame_timeline,
                                                    uint32 initial_sampled_capacity) {
  device_ = device;
  frame_timeline_ = frame_timeline;
  delete_queue_ = delete_queue;
  reserve_descriptor_slots(initial_sampled_capacity, 0);

  const gpu::TextureDesc desc{.usage = upload_usage};
  auto image = place(desc);
  if (!image) {
    return std::unexpected(std::move(image.error()));
  }
  gpu::UploadQueue uploads(device, gpu::UploadQueue::alignment, 0, 1);
  TextureUploadBatch batch(*this, uploads);
  batch.initialize(*image);
  constexpr std::array<byte, 4> pixel{0, 0, 0, 255};
  gpu::upload_texture(uploads, image->native(), desc, {pixel.data(), pixel.size()});
  batch.wait();
  fallback_ = std::move(*image);
  return {};
}

void TextureStore::shutdown() noexcept {
  gpu::destroy_texture_descriptor_heap(std::exchange(descriptors_, nullptr));
  fallback_ = {};
  ASSERT(pages_.empty());
  occupied_.clear();
  free_slots_.clear();
  device_ = nullptr;
  frame_timeline_ = nullptr;
}

void TextureStore::reserve_descriptor_slots(uint32 additional, uint64 last_frame) {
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
  const uint32 required = uint64{old_capacity} + additional - free_slots_.size();
  const auto minimum = static_cast<uint32>(required);
  auto capacity = static_cast<uint32>(
      std::max(required, std::min<uint32>(2ul * old_capacity, std::numeric_limits<uint32>::max())));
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

std::expected<Texture, std::string> TextureStore::place(const gpu::TextureDesc& desc) {
  const auto alignment = gpu::get_device_caps(device_).texture_heap_alignment;
  const auto requirements = gpu::get_texture_size_align(device_, desc);
  const auto units =
      alignment ? requirements.size / alignment + (requirements.size % alignment != 0) : 0;
  if (!units || !requirements.align || alignment % requirements.align != 0 ||
      units > std::numeric_limits<uint32>::max() ||
      units > std::numeric_limits<uint64>::max() / alignment) {
    return std::unexpected(
        std::format("Unsupported texture placement for {}x{}", desc.extent.x, desc.extent.y));
  }
  for (auto& page : pages_) {
    if (auto placement = page.allocator.allocate(desc); placement.texture) {
      ++page.live;
      return Texture(this, &page, placement);
    }
  }
  const auto page_units = std::max(units, placement_page_bytes / alignment);
  const auto heap = gpu::create_texture_heap(device_, page_units * alignment);
  if (!heap.owner) {
    return std::unexpected(
        std::format("Cannot allocate a {} byte texture heap", page_units * alignment));
  }
  const auto capacity = static_cast<uint32>(
      std::min<uint64>(page_units, gpu::HeapAllocator::maximum_allocation_count));
  const auto page = pages_.emplace(pages_.end(), device_, heap, capacity);
  if (auto placement = page->allocator.allocate(desc); placement.texture) {
    ++page->live;
    return Texture(this, &*page, placement);
  }
  pages_.erase(page);
  return std::unexpected(std::format("Cannot place texture {}x{}", desc.extent.x, desc.extent.y));
}

std::expected<Texture, std::string> TextureStore::create(const gpu::TextureDesc& desc,
                                                         TextureMipViews mip_views) {
  const bool sampled = has_usage(desc.usage, gpu::TextureUsage::sampled);
  const bool single_mip_views = mip_views == TextureMipViews::SampledAndStorage;
  if (single_mip_views && (!sampled || !has_usage(desc.usage, gpu::TextureUsage::storage))) {
    return std::unexpected("Per-mip views require sampled and storage texture usage");
  }
  const auto required = uint64{sampled} + (single_mip_views ? 2ull * desc.mip_levels : 0);
  if (free_slots_.size() < required) {
    return std::unexpected("Texture descriptor heap is full");
  }

  auto texture = place(desc);
  if (!texture) {
    return texture;
  }
  if (single_mip_views) {
    texture->mip_views_ = std::make_unique<TextureMipView[]>(desc.mip_levels);
  }
  if (sampled) {
    texture->binding_ = allocate_descriptor(texture->native(), gpu::TextureDescriptorType::sampled);
  }
  if (single_mip_views) {
    for (uint32 mip = 0; mip < desc.mip_levels; ++mip) {
      const gpu::TextureDescriptorDesc view{.base_mip = mip, .mip_count = 1};
      texture->mip_views_[mip] = {
          .sampled =
              allocate_descriptor(texture->native(), gpu::TextureDescriptorType::sampled, view),
          .storage =
              allocate_descriptor(texture->native(), gpu::TextureDescriptorType::storage, view),
      };
      ++texture->mip_view_count_;
    }
  }
  return texture;
}

uint32 TextureStore::allocate_descriptor(const gpu::Texture* texture,
                                         gpu::TextureDescriptorType type,
                                         const gpu::TextureDescriptorDesc& view) {
  const auto index = free_slots_.back();
  free_slots_.pop_back();
  occupied_[index] = true;
  gpu::write_texture_descriptor(descriptors_, index, texture, type, view);
  return index;
}

void TextureStore::bind_descriptor_heap(gpu::CommandBuffer* commands) const {
  gpu::set_texture_descriptor_heap(commands, descriptors_);
}

void TextureStore::retire(Texture&& texture, uint64 last_use, gpu::RenderView* view) noexcept {
  ASSERT(texture.store_ == this && texture.native());
  delete_queue_->defer(
      last_use, [this, page = texture.page_, placement = texture.placement_,
                 binding = texture.binding_, mip_views = texture.mip_views_.release(),
                 mip_view_count = std::exchange(texture.mip_view_count_, 0u), view]() noexcept {
        gpu::destroy_render_view(view);
        const std::unique_ptr<TextureMipView[]> views(mip_views);
        release(page, placement, binding, {views.get(), mip_view_count});
      });
  texture.placement_ = {};
  texture.binding_ = Texture::no_binding;
}

void TextureStore::release_descriptor(uint32 binding) noexcept {
  gpu::write_texture_descriptor(descriptors_, binding, fallback_.native(),
                                gpu::TextureDescriptorType::sampled);
  occupied_[binding] = false;
  free_slots_.push_back(binding);
}

void TextureStore::release(Texture::Page* page, gpu::PlacedTexture placement, uint32 binding,
                           std::span<const TextureMipView> mip_views) noexcept {
  if (binding != Texture::no_binding) {
    release_descriptor(binding);
  }
  for (const auto& view : mip_views) {
    release_descriptor(view.sampled);
    release_descriptor(view.storage);
  }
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

std::expected<Texture, std::string> TextureUploadBatch::upload(ImageView image,
                                                               MipGeneration mipmaps) {
  const auto format = gpu::get_texture_format_info(image.format);
  if (!image.extent.x || !image.extent.y || !format.bytes_per_block ||
      (format.depth && format.stencil) || format.bytes_per_block > uploads_.stats().capacity) {
    return std::unexpected("Invalid or unsupported texture upload extent or format");
  }
  const auto max_levels = std::bit_width(std::max(image.extent.x, image.extent.y));
  if (image.additional_mips.size() >= static_cast<size_t>(max_levels)) {
    return std::unexpected("Too many texture mip levels for the image extent");
  }
  if (!has_level_bytes(image.pixels, image.extent, format)) {
    return std::unexpected("Texture level zero has the wrong byte count");
  }

  auto extent = image.extent;
  for (const auto level : image.additional_mips) {
    extent = next_mip_extent(extent);
    if (!has_level_bytes(level, extent, format)) {
      return std::unexpected("A supplied texture mip has the wrong byte count");
    }
  }

  std::vector<std::vector<byte>> generated;
  std::vector<gpu::ByteSpan> levels{image.pixels};
  if (mipmaps == MipGeneration::FullChain) {
    if (!image.additional_mips.empty()) {
      return std::unexpected("Mip generation requires only level zero");
    }
    if (image.format != gpu::Format::r8_unorm && image.format != gpu::Format::rgba8_unorm &&
        image.format != gpu::Format::rgba8_srgb) {
      return std::unexpected("CPU mip generation requires R8 UNORM, RGBA8 UNORM, or RGBA8 sRGB");
    }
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
                              .usage = upload_usage};
  auto texture = store_.create(desc);
  if (!texture) {
    return texture;
  }
  initialize(*texture);
  for (uint32 mip = 0; mip < desc.mip_levels; ++mip) {
    gpu::upload_texture(uploads_, texture->native(), desc, levels[mip], {.mip_level = mip});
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
  auto texture = upload({.extent = {static_cast<uint32>(width), static_cast<uint32>(height)},
                         .format = options.format,
                         .pixels = {pixels.get(), row_bytes * static_cast<size_t>(height)}},
                        options.mipmaps);
  if (!texture) {
    return std::unexpected(std::format("{}: {}", filename, texture.error()));
  }
  return texture;
}
} // namespace gfx
