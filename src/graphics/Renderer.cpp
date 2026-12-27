#include "Renderer.hpp"
#include "CookedShaderLibrary.hpp"
#include "ModelLoad.hpp"
#include "NoGraphicsAPI/NoGraphicsAPI.hpp"
#include "NoGraphicsAPI/types.h"
#include "NoGraphicsAPIUtility/bump_allocator.hpp"
#include "NoGraphicsAPIUtility/delete_queue.hpp"
#include "NoGraphicsAPIUtility/math.hpp"
#include "NoGraphicsAPIUtility/upload_queue.hpp"
#include "core/Assert.hpp"
#include "core/FileIo.hpp"
#include "core/Logger.hpp"
#include "debug/ImGuiRenderer.hpp"
#include "depth_reduce_shared.h"
#include "instance_cull_prep_shared.h"
#include "instance_cull_shared.h"
#include "instance_data_shared.h"
#include "meshlet_cull_prep_shared.h"
#include "meshlet_cull_shared.h"
#include "meshlet_pass_shared.h"
#include "post_process_shared.h"
#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstring>
#include <expected>
#include <format>
#include <imgui.h>
#include <memory>
#include <numbers>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gfx {

namespace {

uint32 calculate_mip_levels(uint32 x, uint32 y) {
  uint32 levels = 1;
  while (x > 1 || y > 1) {
    x = std::max(x / 2, 1u);
    y = std::max(y / 2, 1u);
    levels++;
  }
  return levels;
}

constexpr float scene_near_plane = 0.1f;

constexpr auto scene_format = gpu::Format::rgba16_float;
constexpr auto depth_format = gpu::Format::d32_float;
constexpr auto display_format = gpu::Format::bgra8_unorm;

float half_to_float(uint16 bits) {
  const uint32 sign = static_cast<uint32>(bits & 0x8000u) << 16u;
  const uint32 exp = (bits >> 10u) & 0x1Fu;
  const uint32 mant = bits & 0x03FFu;
  uint32 out = 0;
  if (exp == 0) {
    if (mant != 0) {
      uint32 m = mant;
      uint32 e = 127u - 14u;
      while ((m & 0x0400u) == 0) {
        m <<= 1u;
        --e;
      }
      out = sign | (e << 23u) | ((m & 0x03FFu) << 13u);
    } else {
      out = sign;
    }
  } else if (exp == 31u) {
    out = sign | 0x7F800000u | (mant << 13u);
  } else {
    out = sign | ((exp + (127u - 15u)) << 23u) | (mant << 13u);
  }
  return std::bit_cast<float>(out);
}

std::array<float4, 6> make_frustum_planes(const float4x4& view_projection) {
  const float4& r0 = view_projection.rows[0];
  const float4& r1 = view_projection.rows[1];
  const float4& r2 = view_projection.rows[2];
  const float4& r3 = view_projection.rows[3];

  std::array<float4, 6> planes{
      r3 + r0, r3 - r0, r3 + r1, r3 - r1, r2, r3 - r2,
  };
  for (float4& plane : planes) {
    const float normal_length = math::length(float3{plane.x, plane.y, plane.z});
    FATAL_IF(normal_length <= 0.0f, "Invalid camera frustum plane");
    plane /= normal_length;
  }
  return planes;
}

} // namespace

void Renderer::DestroyPipeline::operator()(gpu::PSO* pipeline) const {
  gpu::destroy_pso(pipeline);
}

Renderer::Pipelines Renderer::create_graphics_pipelines() {
  const CookedShaderLibrary shaders{core::resource_path("shaders")};
  using ShaderStage = ShaderStageKind;
  Pipelines pipelines;
  const auto store = [&](Pipeline id, std::string_view name, gpu::PSO* pipeline) {
    if (!pipeline) {
      throw std::runtime_error(std::format("Failed to create pipeline {}", name));
    }
    pipelines[static_cast<size_t>(id)].reset(pipeline);
    LINFO("Created pipeline {}", name);
  };

  const auto depth_reduce = shaders.load("depth_reduce:cs_main", ShaderStage::Compute,
                                         {DEPTH_REDUCE_GROUP_SIZE * DEPTH_REDUCE_GROUP_SIZE, 1, 1});
  store(Pipeline::DepthReduce, "DepthReduce",
        gpu::create_compute_pso(device_, depth_reduce.stage()));

  const auto instance_cull =
      shaders.load("instance_cull:cs_main", ShaderStage::Compute, {MESHLET2_TASK_GROUP_SIZE, 1, 1});
  store(Pipeline::InstanceCull, "InstanceCull",
        gpu::create_compute_pso(device_, instance_cull.stage()));

  const auto instance_cull_prep = shaders.load("instance_cull_prep:cs_main", ShaderStage::Compute);
  store(Pipeline::InstanceCullPrep, "InstanceCullPrep",
        gpu::create_compute_pso(device_, instance_cull_prep.stage()));

  const auto meshlet_cull_primary = shaders.load(
      "meshlet_cull:cs_cull_primary", ShaderStage::Compute, {MESHLET2_TASK_GROUP_SIZE, 1, 1});
  store(Pipeline::MeshletCullPrimary, "MeshletCullPrimary",
        gpu::create_compute_pso(device_, meshlet_cull_primary.stage()));

  const auto meshlet_cull_retest = shaders.load("meshlet_cull:cs_cull_retest", ShaderStage::Compute,
                                                {MESHLET2_TASK_GROUP_SIZE, 1, 1});
  store(Pipeline::MeshletCullRetest, "MeshletCullRetest",
        gpu::create_compute_pso(device_, meshlet_cull_retest.stage()));

  const auto meshlet_cull_finalize =
      shaders.load("meshlet_cull_prep:cs_finalize", ShaderStage::Compute);
  store(Pipeline::MeshletCullFinalize, "MeshletCullFinalize",
        gpu::create_compute_pso(device_, meshlet_cull_finalize.stage()));

  const auto meshlet_cull_prep = shaders.load("meshlet_cull_prep:cs_main", ShaderStage::Compute);
  store(Pipeline::MeshletCullPrep, "MeshletCullPrep",
        gpu::create_compute_pso(device_, meshlet_cull_prep.stage()));

  const auto forward_mesh =
      shaders.load("meshlet:mesh_main", ShaderStage::Mesh, {MESHLET_MESH_GROUP_SIZE, 1, 1});
  const auto forward_frag = shaders.load("meshlet:fs_main", ShaderStage::Fragment);
  store(Pipeline::Forward, "Forward",
        gpu::create_mesh_pso(device_, {.mesh = forward_mesh.stage(),
                                       .fragment = forward_frag.stage(),
                                       .color_targets = {{.format = scene_format}},
                                       .depth_format = depth_format,
                                       .rasterization = {.cull = gpu::CullMode::clockwise}}));

  const auto post_vertex = shaders.load("post_process:vs_main", ShaderStage::Vertex);
  const auto post_fragment = shaders.load("post_process:fs_main", ShaderStage::Fragment);
  store(Pipeline::PostProcess, "PostProcess",
        gpu::create_graphics_pso(device_, {.vertex = post_vertex.stage(),
                                           .fragment = post_fragment.stage(),
                                           .color_targets = {{.format = display_format}}}));

  const auto imgui_vertex = shaders.load("imgui:vs_main", ShaderStage::Vertex);
  const auto imgui_fragment = shaders.load("imgui:fs_main", ShaderStage::Fragment);
  using enum gpu::BlendFactor;
  store(Pipeline::ImGui, "ImGui",
        gpu::create_graphics_pso(
            device_, {.vertex = imgui_vertex.stage(),
                      .fragment = imgui_fragment.stage(),
                      .color_targets = {{.format = display_format,
                                         .blend = {.enabled = true,
                                                   .color = {source_alpha, one_minus_source_alpha},
                                                   .alpha = {one, one_minus_source_alpha}}}}}));
  return pipelines;
}

void Renderer::rebuild_and_upload_instance_datas_if_dirty() {
  if (instance_datas_dirty_) {
    instance_datas_dirty_ = false;

    instance_datas_.clear();
    for (const auto& entity : static_render_entities_) {
      instance_datas_.insert(instance_datas_.end(), entity.instance_datas.begin(),
                             entity.instance_datas.end());
    }

    auto old_heap = instance_gpu_data_heap_;
    instance_gpu_data_heap_ = gpu::create_gpu_heap(
        device_, instance_datas_.size() * sizeof(InstanceGPUData), gpu::MemoryType::gpu_only);
    FATAL_IF(!instance_gpu_data_heap_.owner, "Cannot allocate instance GPU data heap");

    gpu::UploadQueue upload_queue{device_};
    upload_queue.upload_buffer(
        gpu::gpu_range(instance_gpu_data_heap_),
        gpu::ByteSpan{instance_datas_.data(), instance_datas_.size() * sizeof(InstanceGPUData)});

    if (old_heap.owner) {
      delete_queue_.defer(latest_timeline_pt_.value,
                          [old_heap]() noexcept { gpu::destroy_gpu_heap(old_heap); });
    }
    upload_queue.wait();
  }
}

void Renderer::rebuild_mesh_gpu_datas_if_dirty() {
  if (mesh_datas_dirty_) {
    mesh_datas_dirty_ = false;

    mesh_gpu_datas_.clear();
    for (const auto& model : resident_models_) {
      mesh_gpu_datas_.insert(mesh_gpu_datas_.end(), model->meshes_cpu.begin(),
                             model->meshes_cpu.end());
    }

    auto old_heap = mesh_gpu_data_heap_;
    mesh_gpu_data_heap_ = gpu::create_gpu_heap(device_, geo_.total_meshes * sizeof(MeshGPUData),
                                               gpu::MemoryType::gpu_only);
    FATAL_IF(!mesh_gpu_data_heap_.owner, "Cannot allocate mesh GPU data heap");

    gpu::UploadQueue upload_queue{device_};
    upload_queue.upload_buffer(
        gpu::gpu_range(mesh_gpu_data_heap_),
        gpu::ByteSpan{mesh_gpu_datas_.data(), geo_.total_meshes * sizeof(MeshGPUData)});

    if (old_heap.owner) {
      delete_queue_.defer(latest_timeline_pt_.value,
                          [old_heap]() noexcept { gpu::destroy_gpu_heap(old_heap); });
    }
    upload_queue.wait();
  }
}

Renderer::Renderer(gpu::Device* device, Options options)
    : device_(device), options_(options), pipelines_(create_graphics_pipelines()),
      latest_timeline_pt_({.semaphore = gpu::create_timeline_semaphore(device_)}),
      delete_queue_(latest_timeline_pt_.semaphore, 2 * static_cast<uint32>(frames_.size())),
      textures_(device_, texture_descriptors_, delete_queue_), material_mgr_(device_) {
  FATAL_IF(gpu::get_device_caps(device_).timestamp_period_ns == 0,
           "NoGraphicsAPI device does not support timestamps, cannot measure GPU frame time");

  for (auto& frame : frames_) {
    frame.timestamps.set_pass_timing_enabled(!options_.benchmark);
    frame.pool = gpu::create_command_pool(device_);
    frame.scratch = gpu::create_gpu_heap(device_, static_cast<uint64>(10 * 1024 * 1024),
                                         gpu::MemoryType::cpu_visible);
    frame.culling_readback =
        gpu::create_gpu_heap(device_, sizeof(MeshletCullState), gpu::MemoryType::readback);
    FATAL_IF(!frame.pool || !frame.scratch.owner || !frame.culling_readback.range.cpu,
             "Cannot allocate frame resources");
  }
  FATAL_IF(!texture_descriptors_.init(device_, delete_queue_, latest_timeline_pt_.semaphore, 512),
           "Cannot initialize texture descriptor store");
  sampler_heap_ = gpu::create_sampler_descriptor_heap(device_, 16);
  FATAL_IF(!sampler_heap_, "Cannot allocate renderer sampler heap");
  gpu::write_sampler_descriptor(sampler_heap_, 0,
                                {.min_filter = gpu::Filter::nearest,
                                 .mag_filter = gpu::Filter::nearest,
                                 .address_u = gpu::AddressMode::repeat,
                                 .address_v = gpu::AddressMode::repeat,
                                 .address_w = gpu::AddressMode::repeat});
  gpu::write_sampler_descriptor(sampler_heap_, 1,
                                {.min_filter = gpu::Filter::nearest,
                                 .mag_filter = gpu::Filter::nearest,
                                 .address_u = gpu::AddressMode::clamp_to_edge,
                                 .address_v = gpu::AddressMode::clamp_to_edge,
                                 .address_w = gpu::AddressMode::clamp_to_edge});
  gpu::write_sampler_descriptor(sampler_heap_, 2,
                                {.min_filter = gpu::Filter::linear,
                                 .mag_filter = gpu::Filter::linear,
                                 .address_u = gpu::AddressMode::clamp_to_edge,
                                 .address_v = gpu::AddressMode::clamp_to_edge,
                                 .address_w = gpu::AddressMode::clamp_to_edge});
  gpu::write_sampler_descriptor(sampler_heap_, 3,
                                {.min_filter = gpu::Filter::linear,
                                 .mag_filter = gpu::Filter::linear,
                                 .address_u = gpu::AddressMode::repeat,
                                 .address_v = gpu::AddressMode::repeat,
                                 .address_w = gpu::AddressMode::repeat});
}

Renderer::~Renderer() {
  if (!device_) {
    return;
  }
  gpu::wait_idle(device_);
  delete_queue_.drain();

  for (auto& frame : frames_) {
    collect_frame_stats(frame);
    gpu::destroy_command_pool(frame.pool);
    gpu::destroy_gpu_heap(frame.scratch);
    gpu::destroy_gpu_heap(frame.culling_readback);
    frame = {};
  }
  pipelines_ = {};
  gpu::destroy_render_view(std::exchange(color_view_, nullptr));
  gpu::destroy_render_view(std::exchange(depth_view_, nullptr));
  gpu::destroy_render_view(std::exchange(display_view_, nullptr));
  color_ = {};
  depth_ = {};
  display_ = {};
  depth_pyramid_.reset();
  for (auto& [data, texture] : imgui_textures_) {
    data->SetTexID(ImTextureID_Invalid);
    data->SetStatus(ImTextureStatus_Destroyed);
  }
  imgui_textures_.clear();
  resident_models_.clear();
  textures_.shutdown();
  texture_descriptors_.shutdown();
  gpu::destroy_sampler_descriptor_heap(std::exchange(sampler_heap_, nullptr));
  gpu::destroy_gpu_heap(instance_gpu_data_heap_);
  gpu::destroy_gpu_heap(mesh_gpu_data_heap_);
  gpu::destroy_timeline_semaphore(latest_timeline_pt_.semaphore);
  latest_timeline_pt_ = {};
  extent_ = {};
  frame_index_ = 0;
}

std::expected<void, std::string>
Renderer::resize_render_target_textures(gpu::CommandBuffer* commands, gpu::uint32x2 extent) {
  const gpu::uint32x3 size{extent.x, extent.y, 1};
  // Half-resolution padded up to a power of two so every mip is an exact 2x2 gather.
  const gpu::uint32x2 pyramid_extent{
      std::bit_ceil(std::max(1u, (size.x + 1) / 2)),
      std::bit_ceil(std::max(1u, (size.y + 1) / 2)),
  };
  const auto mip_count = calculate_mip_levels(pyramid_extent.x, pyramid_extent.y);
  texture_descriptors_.reserve_descriptor_slots(4 + 2 * (mip_count - 1), latest_timeline_pt_.value);
  auto color =
      textures_.create({.extent = size,
                        .format = scene_format,
                        .usage = gpu::TextureUsage::color_attachment | gpu::TextureUsage::sampled |
                                 gpu::TextureUsage::transfer_source});
  const gpu::TextureDesc depth_desc{
      .extent = size,
      .format = depth_format,
      .usage = gpu::TextureUsage::depth_stencil_attachment | gpu::TextureUsage::sampled |
               gpu::TextureUsage::transfer_source,
  };
  auto depth = textures_.create(depth_desc);
  Texture display;
  if (options_.headless_extent) {
    display = textures_.create(
        {.extent = size,
         .format = display_format,
         .usage = gpu::TextureUsage::color_attachment | gpu::TextureUsage::transfer_source});
  }
  auto pyramid_texture =
      textures_.create({.extent = {pyramid_extent.x, pyramid_extent.y, 1},
                        .mip_levels = mip_count,
                        .format = gpu::Format::r32_float,
                        .usage = gpu::TextureUsage::sampled | gpu::TextureUsage::storage});
  auto depth_pyramid = std::make_unique<DepthPyramid>();
  depth_pyramid->texture = std::move(pyramid_texture);
  depth_pyramid->extent = pyramid_extent;
  depth_pyramid->mips.resize(mip_count);
  for (uint32 mip = 1; mip < mip_count; ++mip) {
    auto sampled =
        texture_descriptors_.create(depth_pyramid->texture, gpu::TextureDescriptorType::sampled,
                                    {.base_mip = mip - 1, .mip_count = 1});
    if (!sampled) {
      return std::unexpected(std::move(sampled.error()));
    }
    auto storage =
        texture_descriptors_.create(depth_pyramid->texture, gpu::TextureDescriptorType::storage,
                                    {.base_mip = mip, .mip_count = 1});
    if (!storage) {
      return std::unexpected(std::move(storage.error()));
    }
    depth_pyramid->mips[mip] = {.source = std::move(*sampled), .destination = std::move(*storage)};
  }

  using RenderViewOwner = std::unique_ptr<gpu::RenderView, decltype(&gpu::destroy_render_view)>;
  RenderViewOwner color_view(gpu::create_render_view(color.native()), gpu::destroy_render_view);
  RenderViewOwner depth_view(gpu::create_render_view(depth.native()), gpu::destroy_render_view);
  RenderViewOwner display_view(options_.headless_extent ? gpu::create_render_view(display.native())
                                                        : nullptr,
                               gpu::destroy_render_view);

  if (!color_view || !depth_view || (options_.headless_extent && !display_view)) {
    return std::unexpected("Cannot create scene render views");
  }

  for (const auto* texture : {&color, &depth, &depth_pyramid->texture}) {
    gpu::initialize_texture(commands, texture->native());
  }
  if (options_.headless_extent) {
    gpu::initialize_texture(commands, display.native());
  }

  if (color_view_) {
    struct RenderTargets {
      Texture color;
      Texture depth;
      Texture display;
      std::unique_ptr<DepthPyramid> pyramid;
      RenderViewOwner color_view;
      RenderViewOwner depth_view;
      RenderViewOwner display_view;
    };
    auto old_targets = std::make_unique<RenderTargets>(RenderTargets{
        .color = std::move(color_),
        .depth = std::move(depth_),
        .display = std::move(display_),
        .pyramid = std::move(depth_pyramid_),
        .color_view = RenderViewOwner(color_view_, gpu::destroy_render_view),
        .depth_view = RenderViewOwner(depth_view_, gpu::destroy_render_view),
        .display_view = RenderViewOwner(display_view_, gpu::destroy_render_view),
    });
    delete_queue_.defer(latest_timeline_pt_.value,
                        [targets = old_targets.release()]() noexcept { delete targets; });
  }

  color_ = std::move(color);
  depth_ = std::move(depth);
  display_ = std::move(display);
  depth_pyramid_ = std::move(depth_pyramid);
  color_view_ = color_view.release();
  depth_view_ = depth_view.release();
  display_view_ = display_view.release();
  previous_hiz_ = {};
  extent_ = extent;
  return {};
}

ref_ptr<Model> Renderer::upload_model(const ModelUploadData& model) {
  gpu::UploadQueue upload_queue{device_};
  if (!upload_queue.valid()) {
    throw std::runtime_error("Cannot create upload queue");
  }
  TextureUploadBatch image_uploads{textures_, upload_queue};
  texture_descriptors_.reserve_descriptor_slots(static_cast<uint32>(model.images.size()),
                                                latest_timeline_pt_.value);

  auto& model_gpu = *resident_models_.emplace_back(std::make_unique<ModelGPUResources>());

  for (const auto& image : model.images) {
    auto texture = image_uploads.upload(
        image.path, {.format = gpu::Format::rgba8_unorm, .mipmaps = MipGeneration::FullChain});
    FATAL_IF(!texture, "{}: {}", image.path.string(), texture.error());
    model_gpu.images.push_back(std::move(*texture));
  }

  ref_ptr<Model> result = make_ref<Model>();
  {

    std::vector<MeshGPUData> meshes;
    std::vector<MaterialGPUData> materials;
    uint32 meshlet_draw_count{};

    materials.reserve(model.materials.size());
    for (const auto& material : model.materials) {
      materials.push_back({
          .albedo_idx = model_gpu.images.at(material.albedo_idx).sampled_index().value(),
          .normal_idx = model_gpu.images.at(material.normal_idx).sampled_index().value(),
      });
    }

    meshes.resize(model.meshes.size());
    model_gpu.vertices = vertex_allocator_.allocate(model.vertices);
    model_gpu.indices = index_allocator_.allocate(model.indices);
    model_gpu.meshes = mesh_data_allocator_.allocate(meshes);
    model_gpu.meshlet_vertices = meshlet_vertex_allocator_.allocate(model.meshlet_vertices);
    model_gpu.meshlet_triangles = meshlet_triangle_allocator_.allocate(model.meshlet_triangles);
    model_gpu.meshlets = meshlet_data_allocator_.allocate(model.meshlets);
    model_gpu.material_alloc = material_mgr_.allocate(materials);
    const auto material_base_idx = material_mgr_.get_base_idx(model_gpu.material_alloc);

    for (size_t i = 0; i < model.meshes.size(); ++i) {
      const auto& mesh = model.meshes.at(i);
      meshes[i] = MeshGPUData{
          .meshlets = model_gpu.meshlets.range.gpu + mesh.meshlet_base,
          .meshlet_vertices = model_gpu.meshlet_vertices.range.gpu,
          .meshlet_triangles = model_gpu.meshlet_triangles.range.gpu,
          .vertices = model_gpu.vertices.range.gpu,
          .material_id = material_base_idx + mesh.material_idx,
          .meshlet_count = mesh.meshlet_count,
      };
    }

    uint32 meshlet_range_count{};
    for (uint32 instance_idx = 0; instance_idx < model.mesh_draws.size(); ++instance_idx) {
      const auto& item = model.mesh_draws.at(instance_idx);
      const auto& mesh = model.meshes.at(item.mesh_idx);
      meshlet_range_count +=
          (mesh.meshlet_count + (MESHLET2_TASK_GROUP_SIZE - 1)) / MESHLET2_TASK_GROUP_SIZE;
      meshlet_draw_count += mesh.meshlet_count;
    }

    model_gpu.mesh_instance_count = model.mesh_draws.size();

    upload_queue.upload_buffer(gpu::gpu_range(model_gpu.material_alloc.range),
                               {materials.data(), materials.size() * sizeof(MaterialGPUData)});

    upload_queue.upload_buffer(gpu::gpu_range(model_gpu.vertices.range),
                               {model.vertices.data(), model.vertices.size() * sizeof(Vertex)});
    upload_queue.upload_buffer(gpu::gpu_range(model_gpu.indices.range),
                               {model.indices.data(), model.indices.size() * sizeof(uint32)});
    upload_queue.upload_buffer(
        gpu::gpu_range(model_gpu.meshlet_vertices.range),
        {model.meshlet_vertices.data(), model.meshlet_vertices.size() * sizeof(uint32)});
    upload_queue.upload_buffer(
        gpu::gpu_range(model_gpu.meshlet_triangles.range),
        {model.meshlet_triangles.data(), model.meshlet_triangles.size() * sizeof(MeshletTriangle)});
    upload_queue.upload_buffer(
        gpu::gpu_range(model_gpu.meshlets.range),
        {model.meshlets.data(), model.meshlets.size() * sizeof(MeshletGPUData)});
    ASSERT(!meshes.empty());
    upload_queue.upload_buffer(gpu::gpu_range(model_gpu.meshes.range),
                               {meshes.data(), meshes.size() * sizeof(MeshGPUData)});
    model_gpu.meshlet_draw_count = meshlet_draw_count;
    model_gpu.meshlet_range_max_count = meshlet_range_count;

    model_gpu.meshes_cpu = std::move(meshes);
  }

  // TODO: std move
  result->mesh_draws = model.mesh_draws;
  result->gpu_model_handle = static_cast<uint32>(resident_models_.size() - 1);

  // TODO: async this
  image_uploads.wait();

  geo_.total_meshes += static_cast<uint32>(model_gpu.meshes_cpu.size());
  mesh_datas_dirty_ = true;
  return result;
}

RenderInstanceHandle Renderer::add_model_instance(const ref_ptr<Model>& model, float3 position) {
  ASSERT(model->gpu_model_handle < resident_models_.size());
  const auto& gpu_model = resident_models_[model->gpu_model_handle];

  std::vector<InstanceGPUData> instance_datas;
  instance_datas.reserve(model->mesh_draws.size());
  const float4x4 transform = math::translation(position);
  const float3x4 model_transform{transform.rows[0], transform.rows[1], transform.rows[2]};
  uint32 mesh_base = 0;
  for (uint32 i = 0; i < model->gpu_model_handle; ++i) {
    mesh_base += static_cast<uint32>(resident_models_[i]->meshes_cpu.size());
  }
  for (const auto& draw : model->mesh_draws) {
    instance_datas.push_back(InstanceGPUData{
        .transform = model_transform * draw.transform,
        .mesh_id = mesh_base + draw.mesh_idx,
    });
  }

  geo_.total_meshlet_ranges += gpu_model->meshlet_range_max_count;
  geo_.total_meshlet_draws += gpu_model->meshlet_draw_count;
  auto handle = static_cast<RenderInstanceHandle>(static_render_entities_.size());
  static_render_entities_.emplace_back(
      StaticRenderEntity{.instance_datas = std::move(instance_datas), .position = position});
  instance_datas_dirty_ = true;
  previous_hiz_ = {};
  return handle;
}

bool Renderer::render_frame(const CameraInfo& camera) {
  auto& frame = frames_[frame_index_];
  if (frame.completion.value) {
    gpu::wait_timeline(frame.completion);
    collect_frame_stats(frame);
  }

  delete_queue_.tick();
  gpu::reset_command_pool(frame.pool);
  gpu::BumpAllocator scratch{frame.scratch.range, gpu::get_device_caps(device_).root_alignment};

  auto& frame_gpu_allocator = buffer_allocators_[frame_index_];
  frame_gpu_allocator.clear();

  rebuild_and_upload_instance_datas_if_dirty();
  rebuild_mesh_gpu_datas_if_dirty();

  auto* commands = gpu::begin_commands(frame.pool);
  gpu::RenderView* target_view{};
  gpu::uint32x2 target_extent{};
  if (options_.headless_extent) {
    target_extent = *options_.headless_extent;
  } else {
    const auto drawable = gpu::acquire(commands);
    if (!drawable.render_view) {
      return false;
    }
    target_view = drawable.render_view;
    target_extent = drawable.extent;
  }

  if (target_extent.x != extent_.x || target_extent.y != extent_.y) {
    if (auto result = resize_render_target_textures(commands, target_extent); !result) {
      LWARN("Cannot resize scene targets: {}", result.error());
      if (target_view) {
        gpu::begin_render_pass(
            commands, {.colors = {{.render_view = target_view, .load = gpu::LoadOp::clear}}});
        gpu::end_render_pass(commands);
        present(commands, frame);
        return true;
      }
      gpu::end_commands(commands);
      return false;
    }
  }
  if (options_.headless_extent) {
    target_view = display_view_;
  }

  {
    ScopedTimestampRecorder recorder{frame.timestamps, commands, "frame",
                                     TimestampManager::Scope::Frame};

    auto radians = [](float degrees) { return degrees * std::numbers::pi_v<float> / 180.f; };
    auto projection = math::perspective_rh_zo(
        radians(70.f), static_cast<float>(extent_.x) / static_cast<float>(extent_.y),
        scene_near_plane, 2000.f);
    projection[1][1] *= -1.f;
    const auto view =
        math::look_at_rh(camera.position, camera.position + camera.forward, float3(0, 1, 0));

    const bool draw_ui = !options_.headless_extent;
    const auto imgui_textures =
        draw_ui ? update_imgui_textures() : std::expected<void, std::string>{};
    if (draw_ui && !imgui_textures) {
      LWARN("Cannot update ImGui textures: {}", imgui_textures.error());
    }

    texture_descriptors_.bind_descriptor_heap(commands);
    gpu::set_sampler_descriptor_heap(commands, sampler_heap_);
    render_opaque(commands, scratch, frame, camera.position, view, projection);

    using gpu::Access;
    using gpu::Stage;
    gpu::barrier(commands, Stage::color_output, Access::color_write, Stage::fragment,
                 Access::shader_read);
    {
      SCOPED_GPU_TIMESTAMP(frame.timestamps, commands, "post_process");
      gpu::begin_render_pass(
          commands, {.colors = {{.render_view = target_view, .load = gpu::LoadOp::discard}}});
      gpu::bind_pso(commands, get_pipeline(Pipeline::PostProcess));
      const auto root = scratch.allocate_root<PostProcessRoot>();
      FATAL_IF(!root.cpu, "No room for post process root");
      *root.cpu = {.mult = 1.f, .tex = color_.sampled_index().value()};
      gpu::draw(commands, root.gpu, 3);
      if (draw_ui && imgui_textures) {
        draw_imgui(commands, get_pipeline(Pipeline::ImGui), scratch, extent_);
      }
      gpu::end_render_pass(commands);
    }
  }

  present(commands, frame);
  return true;
}

void Renderer::render_opaque(gpu::CommandBuffer* commands, gpu::BumpAllocator& scratch,
                             Frame& frame, const float3& camera_position, const float4x4& view,
                             const float4x4& projection) {
  const auto view_proj = projection * view;
  auto& frame_gpu_allocator = buffer_allocators_[frame_index_];
  using gpu::Access;
  using gpu::Stage;

  const auto primary_cull_dispatch = frame_gpu_allocator.allocate<ComputeDispatchParams>(1);

  {
    SCOPED_GPU_TIMESTAMP(frame.timestamps, commands, "instance_cull_prep");
    gpu::bind_pso(commands, get_pipeline(Pipeline::InstanceCullPrep));
    const auto root = scratch.allocate_root<InstanceCullPrepPassRoot>();
    FATAL_IF(!root.cpu, "No room for instance cull prep root");
    *root.cpu = InstanceCullPrepPassRoot{
        .output = primary_cull_dispatch.range.gpu,
    };
    gpu::dispatch(commands, root.gpu, {1, 1, 1});
  }

  gpu::barrier(commands, Stage::compute, Access::shader_write, Stage::compute,
               Access::shader_read | Access::shader_write);

  const auto meshlet_ranges = frame_gpu_allocator.allocate<MeshletRange>(geo_.total_meshlet_ranges);
  {
    SCOPED_GPU_TIMESTAMP(frame.timestamps, commands, "instance_cull");
    gpu::bind_pso(commands, get_pipeline(Pipeline::InstanceCull));
    const auto root = scratch.allocate_root<InstanceCullPassRoot>();
    FATAL_IF(!root.cpu, "No room for instance cull root");
    *root.cpu = InstanceCullPassRoot{
        .instance_datas =
            reinterpret_cast<const InstanceGPUData*>(instance_gpu_data_heap_.range.gpu),
        .meshes = reinterpret_cast<const MeshGPUData*>(mesh_gpu_data_heap_.range.gpu),
        .output_meshlet_ranges = meshlet_ranges.range.gpu,
        .meshlet_cull_dispatch_params = primary_cull_dispatch.range.gpu,
        .instance_count = static_cast<uint32>(instance_datas_.size()),
    };

    uint32 group_count_x =
        (instance_datas_.size() + MESHLET2_TASK_GROUP_SIZE - 1) / MESHLET2_TASK_GROUP_SIZE;
    gpu::dispatch(commands, root.gpu, {group_count_x, 1, 1});
  }

  gpu::barrier(commands, Stage::compute, Access::shader_write, Stage::compute,
               Access::shader_read | Access::shader_write);

  const auto cull_state = frame_gpu_allocator.allocate<MeshletCullState>(1).range;
  const auto visible_draws =
      frame_gpu_allocator.allocate<MeshletDraw>(geo_.total_meshlet_draws).range;
  auto* const cull_state_address = reinterpret_cast<byte*>(cull_state.gpu);
  const uint32 draw_batch_count = geo_.total_meshlet_draws / MESHLET_DRAW_BATCH_CAPACITY +
                                  (geo_.total_meshlet_draws % MESHLET_DRAW_BATCH_CAPACITY != 0);
  const auto draw_args = frame_gpu_allocator.allocate<MeshDispatchArgs>(draw_batch_count).range;
  const auto frustum_planes = make_frustum_planes(view_proj);
  const bool has_hiz_history = options_.occlusion_culling && previous_hiz_.mip_count != 0;
  gpu::GpuCpuRange<MeshletDraw> deferred_draws{};
  if (has_hiz_history) {
    deferred_draws = frame_gpu_allocator.allocate<MeshletDraw>(geo_.total_meshlet_draws).range;
  }
  const auto current_hiz = make_hiz_cull_params(view, projection);

  auto dispatch_cull_prep = [&](Pipeline pipeline, bool is_retest) {
    gpu::bind_pso(commands, get_pipeline(pipeline));
    const auto root = scratch.allocate_root<MeshletCullPrepPassRoot>();
    FATAL_IF(!root.cpu, "No room for meshlet cull prep root");
    *root.cpu = {
        .state = cull_state.gpu,
        .primary_dispatch = primary_cull_dispatch.range.gpu,
        .draw_args = draw_args.gpu,
        .draw_batch_count = draw_batch_count,
        .is_retest = is_retest,
    };
    gpu::dispatch(commands, root.gpu, {1, 1, 1});
  };

  auto dispatch_meshlet_cull = [&](Pipeline pipeline, const HiZCullParams& hiz,
                                   gpu::GpuRange dispatch_args, bool is_retest) {
    gpu::bind_pso(commands, get_pipeline(pipeline));
    const auto root = scratch.allocate_root<MeshletCullPassRoot>();
    FATAL_IF(!root.cpu, "No room for meshlet cull root");
    *root.cpu = {
        .hiz = hiz,
        .camera_position = float4{camera_position.x, camera_position.y, camera_position.z, 0.f},
        .instances = reinterpret_cast<const InstanceGPUData*>(instance_gpu_data_heap_.range.gpu),
        .meshlet_ranges = meshlet_ranges.range.gpu,
        .meshes = reinterpret_cast<const MeshGPUData*>(mesh_gpu_data_heap_.range.gpu),
        .visible_draws = visible_draws.gpu,
        .deferred_draws = deferred_draws.gpu,
        .state = cull_state.gpu,
    };
    std::ranges::copy(frustum_planes, root.cpu->frustum_planes);
    gpu::dispatch_indirect(commands, root.gpu, dispatch_args);
    gpu::barrier(commands, Stage::compute, Access::shader_write, Stage::compute,
                 Access::shader_read | Access::shader_write);
    dispatch_cull_prep(Pipeline::MeshletCullFinalize, is_retest);
    gpu::barrier(commands, Stage::compute, Access::shader_write, Stage::indirect | Stage::mesh,
                 Access::indirect_read | Access::shader_read);
  };

  auto draw_visible_meshlets = [&](gpu::LoadOp load_op, bool is_retest) {
    gpu::begin_render_pass(commands, {.colors = {{.render_view = color_view_,
                                                  .load = load_op,
                                                  .clear = {0.1f, 0.2f, 0.2f, 1.f}}},
                                      .depth = {.render_view = depth_view_, .load = load_op}});
    gpu::set_depth_stencil(
        commands, {.depth_test = true, .depth_write = true, .depth_compare = gpu::CompareOp::less});
    gpu::bind_pso(commands, get_pipeline(Pipeline::Forward));
    const auto stats_offset =
        is_retest ? offsetof(MeshletCullState, retest) : offsetof(MeshletCullState, primary);
    const auto* stats =
        reinterpret_cast<const MeshletDrawStats*>(cull_state_address + stats_offset);
    draw_static_models(commands, scratch, view_proj, visible_draws.gpu, stats, draw_args,
                       draw_batch_count);
    gpu::end_render_pass(commands);
  };

  dispatch_cull_prep(Pipeline::MeshletCullPrep, false);
  gpu::barrier(commands, Stage::compute, Access::shader_write,
               Stage::compute | Stage::dispatch_indirect,
               Access::shader_read | Access::shader_write | Access::indirect_read);
  {
    SCOPED_GPU_TIMESTAMP(frame.timestamps, commands, "cull_primary");
    dispatch_meshlet_cull(Pipeline::MeshletCullPrimary,
                          has_hiz_history ? previous_hiz_ : HiZCullParams{},
                          gpu::gpu_range(primary_cull_dispatch.range), false);
  }
  gpu::barrier(commands, Stage::fragment | Stage::depth_stencil_tests | Stage::color_output,
               Access::shader_read | Access::depth_stencil_write | Access::color_write,
               Stage::color_output | Stage::depth_stencil_tests,
               Access::color_write | Access::depth_stencil_write);
  {
    SCOPED_GPU_TIMESTAMP(frame.timestamps, commands, "draw_primary");
    draw_visible_meshlets(gpu::LoadOp::clear, false);
  }

  if (options_.occlusion_culling) {
    SCOPED_GPU_TIMESTAMP(frame.timestamps, commands, "hiz");
    build_depth_pyramid(commands, scratch);
  }

  if (has_hiz_history) {
    {
      SCOPED_GPU_TIMESTAMP(frame.timestamps, commands, "cull_retest");
      gpu::barrier(commands, Stage::compute | Stage::mesh | Stage::indirect,
                   Access::shader_write | Access::shader_read | Access::indirect_read,
                   Stage::compute | Stage::dispatch_indirect,
                   Access::shader_read | Access::shader_write | Access::indirect_read);
      dispatch_meshlet_cull(
          Pipeline::MeshletCullRetest, current_hiz,
          {.gpu = cull_state_address + offsetof(MeshletCullState, retest_groups_x),
           .size = 3 * sizeof(uint32)},
          true);
    }
    {
      SCOPED_GPU_TIMESTAMP(frame.timestamps, commands, "draw_retest");
      gpu::barrier(commands, Stage::compute | Stage::depth_stencil_tests | Stage::color_output,
                   Access::shader_read | Access::depth_stencil_write | Access::color_write,
                   Stage::depth_stencil_tests | Stage::color_output,
                   Access::depth_stencil_read | Access::depth_stencil_write | Access::color_read |
                       Access::color_write);
      draw_visible_meshlets(gpu::LoadOp::load, true);
    }
    SCOPED_GPU_TIMESTAMP(frame.timestamps, commands, "hiz_final");
    build_depth_pyramid(commands, scratch);
  }

  if (options_.occlusion_culling) {
    previous_hiz_ = current_hiz;
  }

  gpu::barrier(commands, Stage::compute, Access::shader_write, Stage::transfer,
               Access::transfer_read);
  gpu::copy_memory(commands, gpu::gpu_range(cull_state), gpu::gpu_range(frame.culling_readback));
  gpu::barrier(commands, Stage::transfer, Access::transfer_write, Stage::host, Access::host_read);
  frame.has_culling_stats = true;
}

void Renderer::collect_frame_stats(Frame& frame) {
  if (!frame.completion.value) {
    return;
  }
  if (frame.has_culling_stats) {
    const auto& cull_state =
        *reinterpret_cast<const MeshletCullState*>(frame.culling_readback.range.cpu);
    stats_ = {.primary_triangles = cull_state.primary.triangle_count,
              .retest_triangles = cull_state.retest.triangle_count};
  }
  for (const auto& result : frame.timestamps.read_and_clear(device_, frame.pool)) {
    timestamp_stats_.timers[result.name].push_us(result.duration_us);
    if (options_.benchmark && frame.has_culling_stats && result.name == "frame") {
      LINFO("GPU_BENCH frame={} hiz={} primary={} retest={} gpu_ms={:.6f} extent={}x{}",
            frame.completion.value, options_.occlusion_culling ? options_.hiz_max_extent : 0,
            stats_.primary_triangles, stats_.retest_triangles, result.duration_us / 1000.0,
            extent_.x, extent_.y);
    }
  }
  frame.completion = {};
  frame.has_culling_stats = false;
}

HiZCullParams Renderer::make_hiz_cull_params(const float4x4& view,
                                             const float4x4& projection) const {
  // The viewport [0, W) x [0, H) maps onto [0, W/2) x [0, H/2) inside the padded POT pyramid,
  // so screen UVs in [0, 1] scale by (W / (2 * pyramid.x), H / (2 * pyramid.y)).
  return {
      .view = view,
      .perspective = {projection[0][0], projection[1][1], projection[2][2], projection[2][3]},
      .extent = {depth_pyramid_->extent.x, depth_pyramid_->extent.y},
      .active_extent = {std::max(1u, (extent_.x + 1u) / 2u), std::max(1u, (extent_.y + 1u) / 2u)},
      .mip_count = static_cast<uint32>(depth_pyramid_->mips.size()),
      .texture_index = depth_pyramid_->texture.sampled_index().value(),
      .near_plane = scene_near_plane,
      .uv_scale = {static_cast<float>(extent_.x) / static_cast<float>(depth_pyramid_->extent.x * 2),
                   static_cast<float>(extent_.y) /
                       static_cast<float>(depth_pyramid_->extent.y * 2)},
  };
}

void Renderer::build_depth_pyramid(gpu::CommandBuffer* commands, gpu::BumpAllocator& scratch) {
  using gpu::Access;
  using gpu::Stage;
  gpu::barrier(commands, Stage::depth_stencil_tests | Stage::compute,
               Access::depth_stencil_write | Access::shader_read | Access::shader_write,
               Stage::compute, Access::shader_read | Access::shader_write);
  gpu::bind_pso(commands, get_pipeline(Pipeline::DepthReduce));
  const auto& mips = depth_pyramid_->mips;
  const auto total_mips = static_cast<uint32>(mips.size());

  auto source_extent = extent_;
  auto source_active = extent_;
  auto dst_extent = depth_pyramid_->extent;
  gpu::uint32x2 active_dst{std::max(1u, (extent_.x + 1u) / 2u),
                           std::max(1u, (extent_.y + 1u) / 2u)};

  // Reduce up to DEPTH_REDUCE_MAX_MIPS (6) levels per dispatch (e.g. 12 mips -> 2 dispatches).
  // Only dispatch threadgroups covering the active viewport sub-rect, skipping POT padding.
  for (uint32 start_mip = 0; start_mip < total_mips; start_mip += DEPTH_REDUCE_MAX_MIPS) {
    const uint32 batch_mips = std::min<uint32>(DEPTH_REDUCE_MAX_MIPS, total_mips - start_mip);
    const auto input_tex_id =
        start_mip == 0 ? depth_.sampled_index().value() : mips[start_mip].source.index().value();
    const auto root = scratch.allocate_root<DepthReducePassRoot>();
    FATAL_IF(!root.cpu, "No room for depth reduce root");

    const float2 inv_source_extent{1.0f / static_cast<float>(source_extent.x),
                                   1.0f / static_cast<float>(source_extent.y)};
    // For batch 0, the full depth buffer is valid and SAMPLER_NEAREST_CLAMP handles the edge.
    // For later batches, source_extent is POT so (source_active - 1) / source_extent is exact in
    // float and clamps Gather taps to the region written by the previous batch.
    const float2 max_source_uv =
        start_mip == 0 ? float2{1.0f, 1.0f}
                       : float2{static_cast<float>(source_active.x - 1u) * inv_source_extent.x,
                                static_cast<float>(source_active.y - 1u) * inv_source_extent.y};

    *root.cpu = {
        .inv_source_extent = inv_source_extent,
        .max_source_uv = max_source_uv,
        .dst_extent = {dst_extent.x, dst_extent.y},
        .input_tex_id = input_tex_id,
        .mip_count = batch_mips,
    };
    for (uint32 i = 0; i < batch_mips; ++i) {
      const uint32 level = start_mip + i;
      root.cpu->output_tex_ids[i] = level == 0 ? depth_pyramid_->texture.storage_index().value()
                                               : mips[level].destination.index().value();
    }

    const uint32 groups_x = (active_dst.x + DEPTH_REDUCE_TILE_SIZE - 1u) / DEPTH_REDUCE_TILE_SIZE;
    const uint32 groups_y = (active_dst.y + DEPTH_REDUCE_TILE_SIZE - 1u) / DEPTH_REDUCE_TILE_SIZE;
    gpu::dispatch(commands, root.gpu, {groups_x, groups_y, 1});
    gpu::barrier(commands, Stage::compute, Access::shader_write, Stage::compute,
                 Access::shader_read);

    // Next batch reads from the last mip written here; each dispatched group covers
    // (DEPTH_REDUCE_TILE_SIZE >> last_offset) texels in that mip (1x1 for a full 6-mip batch).
    const uint32 last_offset = batch_mips - 1u;
    source_extent = {std::max(1u, dst_extent.x >> last_offset),
                     std::max(1u, dst_extent.y >> last_offset)};
    const uint32 tile_in_last = DEPTH_REDUCE_TILE_SIZE >> last_offset;
    source_active = {std::min(source_extent.x, groups_x * tile_in_last),
                     std::min(source_extent.y, groups_y * tile_in_last)};
    dst_extent = {std::max(1u, source_extent.x / 2u), std::max(1u, source_extent.y / 2u)};
    active_dst = {std::max(1u, (source_active.x + 1u) / 2u),
                  std::max(1u, (source_active.y + 1u) / 2u)};
  }
}

void Renderer::draw_static_models(gpu::CommandBuffer* commands, gpu::BumpAllocator& scratch,
                                  const float4x4& view_projection, const MeshletDraw* draws,
                                  const MeshletDrawStats* stats,
                                  gpu::GpuCpuRange<MeshDispatchArgs> draw_args,
                                  uint32 batch_count) const {
  const Meshlet2PassRoot draw_root{
      .view_proj = view_projection,
      .materials = reinterpret_cast<const MaterialGPUData*>(material_mgr_.material_heap_.range.gpu),
      .meshlet_draws = draws,
      .instances = reinterpret_cast<const InstanceGPUData*>(instance_gpu_data_heap_.range.gpu),
      .meshes = reinterpret_cast<const MeshGPUData*>(mesh_gpu_data_heap_.range.gpu),
      .stats = stats,
  };
  for (uint32 batch = 0; batch < batch_count; ++batch) {
    const auto root = scratch.allocate_root<Meshlet2PassRoot>();
    FATAL_IF(!root.cpu, "No room for mesh root");
    *root.cpu = draw_root;
    root.cpu->draw_base = batch * MESHLET_DRAW_BATCH_CAPACITY;
    gpu::draw_meshlets_indirect(
        commands, root.gpu,
        {.gpu = reinterpret_cast<byte*>(draw_args.gpu + batch), .size = sizeof(MeshDispatchArgs)});
  }
}

std::expected<Renderer::SceneReadback, std::string>
Renderer::readback_scene(SceneAttachment attachment) const {
  const bool color = attachment == SceneAttachment::Color;
  auto* texture = color ? color_.native() : depth_.native();
  if (!texture || !latest_timeline_pt_.value) {
    return std::unexpected("No rendered scene attachment to read back");
  }

  const std::unique_ptr<gpu::CommandPool, decltype(&gpu::destroy_command_pool)> pool(
      gpu::create_command_pool(device_), gpu::destroy_command_pool);
  const std::unique_ptr<gpu::TimelineSemaphore, decltype(&gpu::destroy_timeline_semaphore)> fence(
      gpu::create_timeline_semaphore(device_), gpu::destroy_timeline_semaphore);
  if (!pool || !fence) {
    return std::unexpected("Cannot create scene readback commands");
  }

  SceneReadback result{.extent = extent_, .channels = color ? 4u : 1u};
  const auto row_components = size_t{extent_.x} * result.channels;
  result.pixels.resize(row_components * extent_.y);
  constexpr uint64 copy_alignment = 256;
  const uint64 component_bytes = color ? sizeof(uint16) : sizeof(float);
  const uint64 row_bytes = row_components * component_bytes;
  const uint64 row_pitch = (row_bytes + copy_alignment - 1) / copy_alignment * copy_alignment;
  const auto staging =
      gpu::create_gpu_heap(device_, row_pitch * extent_.y, gpu::MemoryType::readback);
  if (!staging.range.cpu) {
    gpu::destroy_gpu_heap(staging);
    return std::unexpected("Cannot allocate scene readback buffer");
  }

  auto* commands = gpu::begin_commands(pool.get());
  gpu::barrier(commands, color ? gpu::Stage::color_output : gpu::Stage::depth_stencil_tests,
               color ? gpu::Access::color_write : gpu::Access::depth_stencil_write,
               gpu::Stage::transfer, gpu::Access::transfer_read);
  gpu::copy_texture_to_memory(commands, texture, gpu::gpu_range(staging),
                              {.row_pitch_bytes = row_pitch});
  gpu::barrier(commands, gpu::Stage::transfer, gpu::Access::transfer_write, gpu::Stage::host,
               gpu::Access::host_read);
  gpu::end_commands(commands);
  const gpu::TimelinePoint completion{.semaphore = fence.get(), .value = 1};
  gpu::submit(device_, {.commands = {commands}, .completion = completion});
  gpu::wait_timeline(completion);

  for (uint32 row = 0; row < extent_.y; ++row) {
    float* dst = result.pixels.data() + row * row_components;
    const auto* src = staging.range.cpu + row * row_pitch;
    if (color) {
      const auto* half_row = reinterpret_cast<const uint16*>(src);
      for (size_t i = 0; i < row_components; ++i) {
        dst[i] = half_to_float(half_row[i]);
      }
    } else {
      std::memcpy(dst, src, row_bytes);
    }
  }
  gpu::destroy_gpu_heap(staging);
  return result;
}

void Renderer::on_imgui() const {
  ImGui::Text("%s  %u x %u", "Task / mesh", extent_.x, extent_.y);
  const auto mesh_instances = instance_datas_.size();
  const auto meshlet_candidates = geo_.total_meshlet_draws;
  ImGui::Text("%zu mesh instances, %u meshlet candidates", mesh_instances, meshlet_candidates);
  ImGui::Text("Triangles %u + %u retest", stats_.primary_triangles, stats_.retest_triangles);
  ImGui::Text("%.1f FPS", ImGui::GetIO().Framerate);
  auto gpu_frame_timer_it = timestamp_stats_.timers.find("frame");
  if (gpu_frame_timer_it != timestamp_stats_.timers.end()) {
    const auto& gpu_frame_timer = gpu_frame_timer_it->second;
    ImGui::Text("GPU frame %.2f ms (%.2f) max (%.2f) min", gpu_frame_timer.avg_us() / 1000.0,
                gpu_frame_timer.max_us() / 1000.0, gpu_frame_timer.min_us() / 1000.0);
  }
  for (const auto& [name, timer] : timestamp_stats_.timers) {
    if (name == "frame") {
      continue;
    }
    ImGui::Text("%s %.2f ms (%.2f) max (%.2f) min", name.c_str(), timer.avg_us() / 1000.f,
                timer.max_us() / 1000.f, timer.min_us() / 1000.f);
  }
}

void Renderer::present(gpu::CommandBuffer* commands, Frame& frame) {
  gpu::end_commands(commands);
  ++latest_timeline_pt_.value;
  const gpu::SubmitDesc submit_desc{.commands = {commands}, .completion = latest_timeline_pt_};
  if (options_.headless_extent) {
    gpu::submit(device_, submit_desc);
  } else {
    gpu::submit_and_present(device_, submit_desc);
  }
  frame.completion = latest_timeline_pt_;
  frame_index_ = (frame_index_ + 1) % frames_.size();
}

} // namespace gfx
