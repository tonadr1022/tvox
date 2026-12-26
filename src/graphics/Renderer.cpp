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
#include <cstddef>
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

constexpr auto scene_format = gpu::Format::rgba32_float;
constexpr auto depth_format = gpu::Format::d32_float;
constexpr auto display_format = gpu::Format::bgra8_unorm;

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
                                         {DEPTH_REDUCE_GROUP_SIZE_X, DEPTH_REDUCE_GROUP_SIZE_Y, 1});
  store(Pipeline::DepthReduce, "DepthReduce",
        gpu::create_compute_pso(device_, depth_reduce.stage()));

  const auto instance_cull =
      shaders.load("instance_cull:cs_main", ShaderStage::Compute, {MESHLET2_TASK_GROUP_SIZE, 1, 1});
  store(Pipeline::InstanceCull, "InstanceCull",
        gpu::create_compute_pso(device_, instance_cull.stage()));

  const auto instance_cull_prep = shaders.load("instance_cull_prep:cs_main", ShaderStage::Compute);
  store(Pipeline::InstanceCullPrep, "InstanceCullPrep",
        gpu::create_compute_pso(device_, instance_cull_prep.stage()));

  const auto meshlet_cull =
      shaders.load("meshlet_cull:cs_main", ShaderStage::Compute, {MESHLET2_TASK_GROUP_SIZE, 1, 1});
  store(Pipeline::MeshletCull, "MeshletCull",
        gpu::create_compute_pso(device_, meshlet_cull.stage()));

  const auto meshlet_cull_prep = shaders.load("meshlet_cull_prep:cs_main", ShaderStage::Compute);
  store(Pipeline::MeshletCullPrep, "MeshletCullPrep",
        gpu::create_compute_pso(device_, meshlet_cull_prep.stage()));

  const auto forward_mesh =
      shaders.load("meshlet:mesh_main", ShaderStage::Mesh, {MESHLET2_TASK_GROUP_SIZE, 1, 1});
  const auto forward_frag = shaders.load("meshlet:fs_main", ShaderStage::Fragment);
  store(Pipeline::Forward, "Forward",
        gpu::create_mesh_pso(device_, {.mesh = forward_mesh.stage(),
                                       .fragment = forward_frag.stage(),
                                       .color_targets = {{.format = scene_format}},
                                       .depth_format = depth_format}));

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

Renderer::Renderer(gpu::Device* device)
    : device_(device), pipelines_(create_graphics_pipelines()),
      latest_timeline_pt_({.semaphore = gpu::create_timeline_semaphore(device_)}),
      delete_queue_(latest_timeline_pt_.semaphore, 2 * static_cast<uint32>(frames_.size())),
      material_mgr_(device_) {
  FATAL_IF(gpu::get_device_caps(device_).timestamp_period_ns == 0,
           "NoGraphicsAPI device does not support timestamps, cannot measure GPU frame time");

  for (auto& frame : frames_) {
    frame.pool = gpu::create_command_pool(device_);
    frame.scratch = gpu::create_gpu_heap(device_, static_cast<uint64>(10 * 1024 * 1024),
                                         gpu::MemoryType::cpu_visible);
    FATAL_IF(!frame.pool || !frame.scratch.owner, "Cannot allocate frame resources");
  }
  FATAL_IF(!textures_.init(device_, &delete_queue_, latest_timeline_pt_.semaphore, 512),
           "Cannot initialize texture store");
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
    gpu::destroy_command_pool(frame.pool);
    gpu::destroy_gpu_heap(frame.scratch);
    frame = {};
  }
  pipelines_ = {};
  gpu::destroy_render_view(std::exchange(color_view_, nullptr));
  gpu::destroy_render_view(std::exchange(depth_view_, nullptr));
  gpu::destroy_render_view(std::exchange(last_frame_depth_view_, nullptr));
  color_ = {};
  depth_ = {};
  last_frame_depth_ = {};
  depth_pyramid_ = {};
  for (auto& [data, texture] : imgui_textures_) {
    data->SetTexID(ImTextureID_Invalid);
    data->SetStatus(ImTextureStatus_Destroyed);
  }
  imgui_textures_.clear();
  resident_models_.clear();
  textures_.shutdown();
  gpu::destroy_sampler_descriptor_heap(std::exchange(sampler_heap_, nullptr));
  gpu::destroy_timeline_semaphore(latest_timeline_pt_.semaphore);
  latest_timeline_pt_ = {};
  extent_ = {};
  frame_index_ = 0;
}

std::expected<void, std::string>
Renderer::resize_render_target_textures(gpu::CommandBuffer* commands, gpu::uint32x2 extent) {
  const gpu::uint32x3 size{extent.x, extent.y, 1};
  const auto mip_count = calculate_mip_levels(size.x, size.y);
  textures_.reserve_descriptor_slots(4 + 2 * mip_count, latest_timeline_pt_.value);

  auto color =
      textures_.create({.extent = size,
                        .format = scene_format,
                        .usage = gpu::TextureUsage::color_attachment | gpu::TextureUsage::sampled});
  if (!color) {
    return std::unexpected(std::move(color.error()));
  }

  const gpu::TextureDesc depth_desc{
      .extent = size,
      .format = depth_format,
      .usage = gpu::TextureUsage::depth_stencil_attachment | gpu::TextureUsage::sampled,
  };
  auto depth = textures_.create(depth_desc);
  if (!depth) {
    return std::unexpected(std::move(depth.error()));
  }
  auto last_frame_depth = textures_.create(depth_desc);
  if (!last_frame_depth) {
    return std::unexpected(std::move(last_frame_depth.error()));
  }
  auto depth_pyramid =
      textures_.create({.extent = size,
                        .mip_levels = mip_count,
                        .format = gpu::Format::r32_float,
                        .usage = gpu::TextureUsage::sampled | gpu::TextureUsage::storage},
                       TextureMipViews::SampledAndStorage);
  if (!depth_pyramid) {
    return std::unexpected(std::move(depth_pyramid.error()));
  }

  using RenderViewOwner = std::unique_ptr<gpu::RenderView, decltype(&gpu::destroy_render_view)>;
  RenderViewOwner color_view(gpu::create_render_view(color->native()), gpu::destroy_render_view);
  RenderViewOwner depth_view(gpu::create_render_view(depth->native()), gpu::destroy_render_view);
  RenderViewOwner last_frame_depth_view(gpu::create_render_view(last_frame_depth->native()),
                                        gpu::destroy_render_view);
  if (!color_view || !depth_view || !last_frame_depth_view) {
    return std::unexpected("Cannot create scene render views");
  }

  for (const auto* texture : {&*color, &*depth, &*last_frame_depth, &*depth_pyramid}) {
    gpu::initialize_texture(commands, texture->native());
  }

  if (color_view_) {
    textures_.retire(std::move(color_), latest_timeline_pt_.value, color_view_);
    textures_.retire(std::move(depth_), latest_timeline_pt_.value, depth_view_);
    textures_.retire(std::move(last_frame_depth_), latest_timeline_pt_.value,
                     last_frame_depth_view_);
    textures_.retire(std::move(depth_pyramid_), latest_timeline_pt_.value);
  }

  color_ = std::move(*color);
  depth_ = std::move(*depth);
  last_frame_depth_ = std::move(*last_frame_depth);
  depth_pyramid_ = std::move(*depth_pyramid);
  color_view_ = color_view.release();
  depth_view_ = depth_view.release();
  last_frame_depth_view_ = last_frame_depth_view.release();
  depth_history_valid_ = false;
  extent_ = extent;
  return {};
}

ref_ptr<Model> Renderer::upload_model(const ModelUploadData& model) {
  gpu::UploadQueue upload_queue{device_};
  if (!upload_queue.valid()) {
    throw std::runtime_error("Cannot create upload queue");
  }
  TextureUploadBatch image_uploads{textures_, upload_queue};
  textures_.reserve_descriptor_slots(static_cast<uint32>(model.images.size()),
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

  geo_.total_meshlet_ranges += model_gpu.meshlet_range_max_count;
  geo_.total_meshlet_draws += model_gpu.meshlet_draw_count;
  geo_.total_meshes += static_cast<uint32>(model_gpu.meshes_cpu.size());
  mesh_datas_dirty_ = true;
  return result;
}

RenderInstanceHandle Renderer::add_model_instance(const ref_ptr<Model>& model, float3 position) {
  ASSERT(model->gpu_model_handle < resident_models_.size());
  const auto& gpu_model = resident_models_[model->gpu_model_handle];

  std::vector<InstanceGPUData> instance_datas;
  instance_datas.reserve(model->mesh_draws.size());
  for (const auto& draw : model->mesh_draws) {
    const float4x4 model_transform_4x4 = math::translation(position);
    const float3x4 model_transform{model_transform_4x4.rows[0], model_transform_4x4.rows[1],
                                   model_transform_4x4.rows[2]};
    instance_datas.push_back(InstanceGPUData{
        .transform = model_transform * draw.transform,
        .mesh_id = draw.mesh_idx,
    });
  }

  auto handle = static_cast<RenderInstanceHandle>(static_render_entities_.size());
  static_render_entities_.emplace_back(
      StaticRenderEntity{.instance_datas = std::move(instance_datas), .position = position});
  instance_datas_dirty_ = true;
  return handle;
}

bool Renderer::render_frame(const CameraInfo& camera) {
  auto& frame = frames_[frame_index_];
  if (frame.completion.value) {
    gpu::wait_timeline(frame.completion);
    {
      auto read_result = frame.timestamps.read_and_clear(device_, frame.pool);
      for (const auto& result : read_result) {
        timestamp_stats_.timers[result.name].push_us(result.duration_us);
      }
    }

    frame.completion = {};
  }

  delete_queue_.tick();
  gpu::reset_command_pool(frame.pool);
  gpu::BumpAllocator scratch{frame.scratch.range, gpu::get_device_caps(device_).root_alignment};

  auto& frame_gpu_allocator = buffer_allocators_[frame_index_];
  frame_gpu_allocator.clear();

  rebuild_and_upload_instance_datas_if_dirty();
  rebuild_mesh_gpu_datas_if_dirty();

  auto* commands = gpu::begin_commands(frame.pool);
  const auto drawable = gpu::acquire(commands);
  if (!drawable.render_view) {
    return false;
  }

  if (drawable.extent.x != extent_.x || drawable.extent.y != extent_.y) {
    if (auto result = resize_render_target_textures(commands, drawable.extent); !result) {
      LWARN("Cannot resize scene targets: {}", result.error());
      gpu::begin_render_pass(commands, {.colors = {{.render_view = drawable.render_view,
                                                    .load = gpu::LoadOp::clear}}});
      gpu::end_render_pass(commands);
      present(commands, frame);
      return true;
    }
  }
  std::swap(last_frame_depth_, depth_);
  std::swap(last_frame_depth_view_, depth_view_);

  {
    ScopedTimestampRecorder recorder{frame.timestamps, commands, "frame"};

    auto radians = [](float degrees) { return degrees * std::numbers::pi_v<float> / 180.f; };
    auto projection = math::perspective_rh_zo(
        radians(70.f), static_cast<float>(extent_.x) / static_cast<float>(extent_.y), 0.1f, 2000.f);
    projection[1][1] *= -1.f;
    const auto view =
        math::look_at_rh(camera.position, camera.position + camera.forward, float3(0, 1, 0));
    const auto view_proj = projection * view;

    const auto imgui_textures = update_imgui_textures();
    if (!imgui_textures) {
      LWARN("Cannot update ImGui textures: {}", imgui_textures.error());
    }

    textures_.bind_descriptor_heap(commands);
    gpu::set_sampler_descriptor_heap(commands, sampler_heap_);
    using gpu::Access;
    using gpu::Stage;

    const auto meshlet_draw_dispatch_params = frame_gpu_allocator.allocate<MeshDispatchParams>(1);
    FATAL_IF(!meshlet_draw_dispatch_params.range.gpu, "No room for meshlet dispatch arguments");

    const auto meshlet_cull_dispatch_params =
        frame_gpu_allocator.allocate<ComputeDispatchParams>(1);
    if (depth_history_valid_) {
      SCOPED_GPU_TIMESTAMP(frame.timestamps, commands, "depth_reduce");
      gpu::barrier(commands, Stage::depth_stencil_tests | Stage::compute,
                   Access::depth_stencil_write | Access::shader_write, Stage::compute,
                   Access::shader_read | Access::shader_write);
      gpu::bind_pso(commands, get_pipeline(Pipeline::DepthReduce));

      auto input_tex_id = last_frame_depth_.sampled_index().value();
      auto source_extent = extent_;
      auto destination_extent = extent_;
      for (const auto& mip : depth_pyramid_.mip_views()) {
        const auto root = scratch.allocate_root<DepthReducePassRoot>();
        FATAL_IF(!root.cpu, "No room for depth reduce root");
        *root.cpu = {
            .source_extent = {source_extent.x, source_extent.y},
            .destination_extent = {destination_extent.x, destination_extent.y},
            .input_tex_id = input_tex_id,
            .output_tex_id = mip.storage,
        };
        const auto groups_x =
            (destination_extent.x + DEPTH_REDUCE_GROUP_SIZE_X - 1) / DEPTH_REDUCE_GROUP_SIZE_X;
        const auto groups_y =
            (destination_extent.y + DEPTH_REDUCE_GROUP_SIZE_Y - 1) / DEPTH_REDUCE_GROUP_SIZE_Y;
        gpu::dispatch(commands, root.gpu, {groups_x, groups_y, 1});
        gpu::barrier(commands, Stage::compute, Access::shader_write, Stage::compute,
                     Access::shader_read);

        input_tex_id = mip.sampled;
        source_extent = destination_extent;
        destination_extent = {std::max(1u, destination_extent.x / 2),
                              std::max(1u, destination_extent.y / 2)};
      }
    }

    {
      SCOPED_GPU_TIMESTAMP(frame.timestamps, commands, "instance_cull_prep");
      gpu::bind_pso(commands, get_pipeline(Pipeline::InstanceCullPrep));
      const auto root = scratch.allocate_root<InstanceCullPrepPassRoot>();
      FATAL_IF(!root.cpu, "No room for instance cull prep root");
      *root.cpu = InstanceCullPrepPassRoot{
          .output = meshlet_cull_dispatch_params.range.gpu,
      };
      gpu::dispatch(commands, root.gpu, {1, 1, 1});
    }

    gpu::barrier(commands, Stage::compute, Access::shader_write, Stage::compute,
                 Access::shader_read | Access::shader_write);

    const auto meshlet_range_buf =
        frame_gpu_allocator.allocate<MeshletRange>(geo_.total_meshlet_ranges);
    {
      SCOPED_GPU_TIMESTAMP(frame.timestamps, commands, "instance_cull");
      gpu::bind_pso(commands, get_pipeline(Pipeline::InstanceCull));
      const auto root = scratch.allocate_root<InstanceCullPassRoot>();
      FATAL_IF(!root.cpu, "No room for instance cull root");
      *root.cpu = InstanceCullPassRoot{
          .instance_datas =
              reinterpret_cast<const InstanceGPUData*>(instance_gpu_data_heap_.range.gpu),
          .meshes = reinterpret_cast<const MeshGPUData*>(mesh_gpu_data_heap_.range.gpu),
          .output_meshlet_ranges = meshlet_range_buf.range.gpu,
          .meshlet_cull_dispatch_params = meshlet_cull_dispatch_params.range.gpu,
          .instance_count = static_cast<uint32>(instance_datas_.size()),
      };

      uint32 group_count_x =
          (instance_datas_.size() + MESHLET2_TASK_GROUP_SIZE - 1) / MESHLET2_TASK_GROUP_SIZE;
      gpu::dispatch(commands, root.gpu, {group_count_x, 1, 1});
    }

    gpu::barrier(commands, Stage::compute, Access::shader_write, Stage::compute,
                 Access::shader_read | Access::shader_write);

    {
      SCOPED_GPU_TIMESTAMP(frame.timestamps, commands, "meshlet_cull_prep");
      gpu::bind_pso(commands, get_pipeline(Pipeline::MeshletCullPrep));
      const auto root = scratch.allocate_root<MeshletCullPrepPassRoot>();
      FATAL_IF(!root.cpu, "No room for meshlet cull prep root");
      *root.cpu = MeshletCullPrepPassRoot{
          .meshlet_draw_dispatch_params = meshlet_draw_dispatch_params.range.gpu,
      };
      gpu::dispatch(commands, root.gpu, {1, 1, 1});
    }

    gpu::barrier(commands, Stage::compute, Access::shader_write, Stage::compute,
                 Access::shader_read | Access::shader_write);

    Allocation<MeshletDraw> meshlet_draws_alloc{};

    {
      SCOPED_GPU_TIMESTAMP(frame.timestamps, commands, "meshlet_cull");
      gpu::bind_pso(commands, get_pipeline(Pipeline::MeshletCull));
      const auto root = scratch.allocate_root<MeshletCullPassRoot>();
      FATAL_IF(!root.cpu, "No room for meshlet cull root");
      ASSERT(!resident_models_.empty(), "No resident models");

      meshlet_draws_alloc = frame_gpu_allocator.allocate<MeshletDraw>(geo_.total_meshlet_draws);

      *root.cpu = MeshletCullPassRoot{
          .view_proj = view_proj,
          .instances = reinterpret_cast<const InstanceGPUData*>(instance_gpu_data_heap_.range.gpu),
          .meshlet_ranges = meshlet_range_buf.range.gpu,
          .meshes = reinterpret_cast<const MeshGPUData*>(mesh_gpu_data_heap_.range.gpu),
          .output_meshlet_draws = meshlet_draws_alloc.range.gpu,
          .meshlet_draw_dispatch_params = meshlet_draw_dispatch_params.range.gpu,
      };
      auto frustum_planes = make_frustum_planes(view_proj);
      for (size_t i = 0; i < frustum_planes.size(); ++i) {
        root.cpu->frustum_planes[i] = frustum_planes[i];
      }

      gpu::dispatch_indirect(commands, root.gpu,
                             gpu::gpu_range(meshlet_cull_dispatch_params.range));
    }

    gpu::barrier(commands, Stage::compute, Access::shader_write, Stage::indirect | Stage::mesh,
                 Access::indirect_read | Access::shader_read);

    gpu::barrier(commands, Stage::compute | Stage::fragment | Stage::depth_stencil_tests,
                 Access::shader_read | Access::depth_stencil_write,
                 Stage::color_output | Stage::depth_stencil_tests,
                 Access::color_write | Access::depth_stencil_write);
    {
      SCOPED_GPU_TIMESTAMP(frame.timestamps, commands, "forward");
      gpu::begin_render_pass(commands, {.colors = {{.render_view = color_view_,
                                                    .load = gpu::LoadOp::clear,
                                                    .clear = {0.1f, 0.2f, 0.2f, 1.f}}},
                                        .depth = {.render_view = depth_view_,
                                                  .load = gpu::LoadOp::clear,
                                                  .store = gpu::StoreOp::store}});
      gpu::set_depth_stencil(
          commands,
          {.depth_test = true, .depth_write = true, .depth_compare = gpu::CompareOp::less});
      gpu::bind_pso(commands, get_pipeline(Pipeline::Forward));
      draw_static_models(commands, scratch, view_proj, meshlet_draw_dispatch_params.range,
                         meshlet_draws_alloc.range);
      gpu::end_render_pass(commands);
      depth_history_valid_ = true;
    }

    gpu::barrier(commands, Stage::color_output, Access::color_write, Stage::fragment,
                 Access::shader_read);
    {
      SCOPED_GPU_TIMESTAMP(frame.timestamps, commands, "post_process");
      gpu::begin_render_pass(commands, {.colors = {{.render_view = drawable.render_view,
                                                    .load = gpu::LoadOp::discard}}});
      gpu::bind_pso(commands, get_pipeline(Pipeline::PostProcess));
      const auto root = scratch.allocate_root<PostProcessRoot>();
      FATAL_IF(!root.cpu, "No room for post process root");
      *root.cpu = {.mult = 1.f, .tex = color_.sampled_index().value()};
      gpu::draw(commands, root.gpu, 3);
      if (imgui_textures) {
        draw_imgui(commands, get_pipeline(Pipeline::ImGui), scratch, extent_);
      }
      gpu::end_render_pass(commands);
    }
  }

  present(commands, frame);
  return true;
}

void Renderer::draw_static_models(gpu::CommandBuffer* commands, gpu::BumpAllocator& scratch,
                                  const float4x4& view_projection,
                                  gpu::GpuCpuRange<MeshDispatchParams> draw_buf,
                                  gpu::GpuCpuRange<MeshletDraw> meshlet_draws) const {
  const auto root = scratch.allocate_root<Meshlet2PassRoot>();
  FATAL_IF(!root.cpu, "No room for mesh root");
  FATAL_IF(resident_models_.empty(), "No resident models");

  *root.cpu = Meshlet2PassRoot{
      .view_proj = view_projection,
      .materials = reinterpret_cast<const MaterialGPUData*>(material_mgr_.material_heap_.range.gpu),
      .meshlet_draws = meshlet_draws.gpu,
      .instances = reinterpret_cast<const InstanceGPUData*>(instance_gpu_data_heap_.range.gpu),
      .meshes = reinterpret_cast<const MeshGPUData*>(mesh_gpu_data_heap_.range.gpu),
  };

  gpu::draw_meshlets_indirect(commands, root.gpu, gpu::gpu_range(draw_buf));
}

void Renderer::on_imgui() const {
  ImGui::Text("%s  %u x %u", "Task / mesh", extent_.x, extent_.y);
  size_t mesh_instances{};
  size_t meshlet_candidates{};
  for (const auto& model : resident_models_) {
    mesh_instances += model->mesh_instance_count;
    meshlet_candidates += model->meshlet_draw_count;
  }
  ImGui::Text("%zu mesh instances, %zu meshlet candidates", mesh_instances, meshlet_candidates);
  ImGui::Text("%.1f FPS", ImGui::GetIO().Framerate);
  auto gpu_frame_timer_it = timestamp_stats_.timers.find("frame");
  if (gpu_frame_timer_it != timestamp_stats_.timers.end()) {
    const auto& gpu_frame_timer = gpu_frame_timer_it->second;
    ImGui::Text("GPU frame %.2f ms (%.2f) max (%.2f) min", gpu_frame_timer.avg_us(),
                gpu_frame_timer.max_us(), gpu_frame_timer.min_us());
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
  gpu::submit_and_present(device_, {.commands = {commands}, .completion = latest_timeline_pt_});
  frame.completion = latest_timeline_pt_;
  frame_index_ = (frame_index_ + 1) % frames_.size();
}

} // namespace gfx
