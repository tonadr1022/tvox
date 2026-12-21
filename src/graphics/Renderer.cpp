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
#include "instance_cull_prep_shared.h"
#include "instance_cull_shared.h"
#include "meshlet2_shared.h"
#include "meshlet_cull_prep_shared.h"
#include "meshlet_cull_shared.h"
#include "meshlet_pass_shared.h"
#include "post_process_shared.h"
#include <cstddef>
#include <expected>
#include <format>
#include <imgui.h>
#include <map>
#include <numbers>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gfx {

namespace {

constexpr auto scene_format = gpu::Format::rgba32_float;
constexpr auto depth_format = gpu::Format::d32_float;
constexpr auto display_format = gpu::Format::bgra8_unorm;

} // namespace

void Renderer::DestroyPipeline::operator()(gpu::PSO* pipeline) const {
  gpu::destroy_pso(pipeline);
}

Renderer::Pipelines Renderer::create_graphics_pipelines() {
#ifndef __APPLE__
  FATAL("TODO support linux windows when adding vulkan support");
#endif
  FATAL_IF(gpu::get_device_caps(device_).timestamp_period_ns == 0,
           "NoGraphicsAPI device does not support timestamps, cannot measure GPU frame time");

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

  const auto instance_cull =
      shaders.load("instance_cull:cs_main", ShaderStage::Compute, MESHLET2_TASK_GROUP_SIZE);
  store(Pipeline::InstanceCull, "InstanceCull",
        gpu::create_compute_pso(device_, instance_cull.stage()));

  const auto instance_cull_prep = shaders.load("instance_cull_prep:cs_main", ShaderStage::Compute);
  store(Pipeline::InstanceCullPrep, "InstanceCullPrep",
        gpu::create_compute_pso(device_, instance_cull_prep.stage()));

  const auto meshlet_cull =
      shaders.load("meshlet_cull:cs_main", ShaderStage::Compute, MESHLET2_TASK_GROUP_SIZE);
  store(Pipeline::MeshletCull, "MeshletCull",
        gpu::create_compute_pso(device_, meshlet_cull.stage()));

  const auto meshlet_cull_prep = shaders.load("meshlet_cull_prep:cs_main", ShaderStage::Compute);
  store(Pipeline::MeshletCullPrep, "MeshletCullPrep",
        gpu::create_compute_pso(device_, meshlet_cull_prep.stage()));

  const auto forward2_mesh =
      shaders.load("meshlet2:mesh_main", ShaderStage::Mesh, MESHLET2_TASK_GROUP_SIZE);
  const auto forward2_fragment = shaders.load("meshlet2:fs_main", ShaderStage::Fragment);
  store(Pipeline::Forward2, "Forward2",
        gpu::create_mesh_pso(device_, {.mesh = forward2_mesh.stage(),
                                       .fragment = forward2_fragment.stage(),
                                       .color_targets = {{.format = scene_format}},
                                       .depth_format = depth_format}));

  const auto forward_task =
      shaders.load("meshlet:task_main", ShaderStage::Task, MESHLET_TASK_GROUP_SIZE);
  const auto forward_mesh =
      shaders.load("meshlet:mesh_main", ShaderStage::Mesh, MESHLET_TASK_GROUP_SIZE);
  const auto forward_fragment = shaders.load("meshlet:fs_main", ShaderStage::Fragment);
  store(Pipeline::Forward, "Forward",
        gpu::create_mesh_pso(device_, {.task = forward_task.stage(),
                                       .mesh = forward_mesh.stage(),
                                       .fragment = forward_fragment.stage(),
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

Renderer::Renderer(gpu::Device* device)
    : device_(device), pipelines_(create_graphics_pipelines()),
      latest_timeline_pt_({.semaphore = gpu::create_timeline_semaphore(device_)}),
      delete_queue_(latest_timeline_pt_.semaphore, 2 * static_cast<uint32>(frames_.size())),
      geometry_manager_(device), material_mgr_(device_) {
  for (auto& frame : frames_) {
    frame.pool = gpu::create_command_pool(device_);
    frame.scratch = gpu::create_gpu_heap(device_, static_cast<uint64>(10 * 1024 * 1024),
                                         gpu::MemoryType::cpu_visible);
    FATAL_IF(!frame.pool || !frame.scratch.owner, "Cannot allocate frame resources");
  }
  FATAL_IF(!textures_.init(device_, &delete_queue_, latest_timeline_pt_.semaphore, 512),
           "Cannot initialize texture store");
  // TODO: maybe something other than 16 samplers...
  samplers_ = gpu::create_sampler_descriptor_heap(device_, 16);
  FATAL_IF(!samplers_, "Cannot allocate renderer sampler heap");
  gpu::write_sampler_descriptor(samplers_, 0);
  gpu::write_sampler_descriptor(
      samplers_, 1,
      {.address_u = gpu::AddressMode::clamp_to_edge, .address_v = gpu::AddressMode::clamp_to_edge});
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
  gpu::destroy_render_view(std::exchange(color_, nullptr));
  gpu::destroy_render_view(std::exchange(depth_, nullptr));
  scene_color_ = {};
  scene_depth_ = {};
  for (auto& [data, texture] : imgui_textures_) {
    data->SetTexID(ImTextureID_Invalid);
    data->SetStatus(ImTextureStatus_Destroyed);
  }
  imgui_textures_.clear();
  resident_models_.clear();
  textures_.shutdown();
  gpu::destroy_sampler_descriptor_heap(std::exchange(samplers_, nullptr));
  gpu::destroy_timeline_semaphore(latest_timeline_pt_.semaphore);
  latest_timeline_pt_ = {};
  extent_ = {};
  frame_index_ = 0;
}

std::expected<void, std::string>
Renderer::resize_render_target_textures(gpu::CommandBuffer* commands, gpu::uint32x2 extent) {
  const gpu::uint32x3 size{extent.x, extent.y, 1};
  auto color =
      textures_.create({.extent = size,
                        .format = scene_format,
                        .usage = gpu::TextureUsage::color_attachment | gpu::TextureUsage::sampled});
  if (!color) {
    return std::unexpected(std::move(color.error()));
  }
  auto depth = textures_.create({.extent = size,
                                 .format = depth_format,
                                 .usage = gpu::TextureUsage::depth_stencil_attachment});
  if (!depth) {
    return std::unexpected(std::move(depth.error()));
  }
  auto* color_view = gpu::create_render_view(color->native());
  auto* depth_view = gpu::create_render_view(depth->native());
  if (!color_view || !depth_view) {
    gpu::destroy_render_view(color_view);
    gpu::destroy_render_view(depth_view);
    return std::unexpected("Cannot create scene render views");
  }
  gpu::initialize_texture(commands, color->native());
  gpu::initialize_texture(commands, depth->native());
  if (color_) {
    textures_.retire(std::move(scene_color_), latest_timeline_pt_.value, color_);
    textures_.retire(std::move(scene_depth_), latest_timeline_pt_.value, depth_);
  }
  scene_color_ = std::move(*color);
  scene_depth_ = std::move(*depth);
  color_ = color_view;
  depth_ = depth_view;
  extent_ = extent;
  return {};
}

std::expected<void, std::string> Renderer::load_scene(std::span<const scene::Instance> instances) {
  std::map<std::filesystem::path, std::vector<float3>> positions_by_model;
  for (const auto& instance : instances) {
    positions_by_model[instance.model_path].push_back(instance.position);
  }

  std::vector<std::unique_ptr<Model>> models;
  models.reserve(positions_by_model.size());
  gpu::UploadQueue upload_queue{device_};
  if (!upload_queue.valid()) {
    return std::unexpected{"Cannot create upload queue"};
  }
  TextureUploadBatch image_uploads{textures_, upload_queue};

  for (const auto& [path, positions] : positions_by_model) {
    const auto model = load_static_gltf_model(path);
    if (!model) {
      return std::unexpected{model.error()};
    }
    if (!std::in_range<uint32>(model->images.size())) {
      return std::unexpected{std::format("{}: too many sampled images", path.string())};
    }
    if (auto slots = textures_.reserve_sampled_slots(static_cast<uint32>(model->images.size()),
                                                     latest_timeline_pt_.value);
        !slots) {
      return std::unexpected{std::format("{}: {}", path.string(), slots.error())};
    }
    auto& resident = *models.emplace_back(std::make_unique<Model>());
    resident.images.reserve(model->images.size());
    for (const auto& image : model->images) {
      auto texture = image_uploads.upload(
          image.path, {.format = gpu::Format::rgba8_unorm, .mipmaps = MipGeneration::FullChain});
      if (!texture) {
        return std::unexpected{std::format("{}: {}", image.path.string(), texture.error())};
      }
      resident.images.push_back(std::move(*texture));
    }
    upload_static_model(upload_queue, resident, *model);
  }

  image_uploads.wait();
  if (!resident_models_.empty()) {
    gpu::wait_idle(device_);
  }
  resident_models_ = std::move(models);
  LINFO("Scene loaded (instances={}, unique models={})", instances.size(), resident_models_.size());
  return {};
}

bool Renderer::render_frame(const CameraInfo& camera) {
  auto& frame = frames_[frame_index_];
  // Wait before resetting the pool or overwriting scratch data the GPU may still be reading.
  if (frame.completion.value) {
    gpu::wait_timeline(frame.completion);
    { // read timestamps back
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

  {
    ScopedTimestampRecorder recorder{frame.timestamps, commands, "frame"};

    auto radians = [](float degrees) { return degrees * std::numbers::pi_v<float> / 180.f; };
    auto projection = math::perspective_rh_zo(
        radians(70.f), static_cast<float>(extent_.x) / static_cast<float>(extent_.y), 0.1f, 2000.f);
    projection[1][1] *= -1.f;
    const auto view =
        math::look_at_rh(camera.position, camera.position + camera.forward, float3(0, 1, 0));

    const auto imgui_textures = update_imgui_textures();
    if (!imgui_textures) {
      LWARN("Cannot update ImGui textures: {}", imgui_textures.error());
    }

    textures_.bind_sampled_heap(commands);
    gpu::set_sampler_descriptor_heap(commands, samplers_);
    using gpu::Access;
    using gpu::Stage;

    const auto meshlet_cull_output = frame_gpu_allocator.allocate<MeshDispatchParams>(1);
    FATAL_IF(!meshlet_cull_output.range.gpu, "No room for meshlet dispatch arguments");

    const auto instance_cull_prep_result = frame_gpu_allocator.allocate<VisibleCount>(1);

    {
      SCOPED_GPU_TIMESTAMP(frame.timestamps, commands, "instance_cull_prep");
      gpu::bind_pso(commands, get_pipeline(Pipeline::InstanceCullPrep));
      const auto root = scratch.allocate_root<InstanceCullPrepPassRoot>();
      FATAL_IF(!root.cpu, "No room for instance cull prep root");
      *root.cpu = InstanceCullPrepPassRoot{
          .output = instance_cull_prep_result.range.gpu,
      };
      gpu::dispatch(commands, root.gpu, {1, 1, 1});
    }

    gpu::barrier(commands, Stage::compute, Access::shader_write, Stage::compute,
                 Access::shader_read | Access::shader_write);

    const auto instance_cull_output = frame_gpu_allocator.allocate<VisibleCount>(1);
    const auto meshlet_range_buf =
        frame_gpu_allocator.allocate<MeshletRange>(resident_models_.front()->meshlet_range_max_cnt);
    {
      SCOPED_GPU_TIMESTAMP(frame.timestamps, commands, "instance_cull");
      gpu::bind_pso(commands, get_pipeline(Pipeline::InstanceCull));
      const auto root = scratch.allocate_root<InstanceCullPassRoot>();
      FATAL_IF(!root.cpu, "No room for instance cull root");
      *root.cpu = InstanceCullPassRoot{
          .instance_datas = resident_models_.front()->geometry_alloc.instance_datas.range.gpu,
          .meshes = resident_models_.front()->geometry_alloc.meshes.range.gpu,
          .output_meshlet_ranges = meshlet_range_buf.range.gpu,
          .output_vis_count = instance_cull_output.range.gpu,
          .instance_count = static_cast<uint32>(resident_models_.front()->mesh_instance_count),
      };

      uint32 group_count_x =
          (resident_models_.front()->mesh_instance_count + MESHLET2_TASK_GROUP_SIZE - 1) /
          MESHLET2_TASK_GROUP_SIZE;
      gpu::dispatch(commands, root.gpu, {group_count_x, 1, 1});
    }

    gpu::barrier(commands, Stage::compute, Access::shader_write, Stage::compute,
                 Access::shader_read | Access::shader_write);

    const auto meshlet_cull_dispatch_params =
        frame_gpu_allocator.allocate<ComputeDispatchParams>(1);
    {
      SCOPED_GPU_TIMESTAMP(frame.timestamps, commands, "meshlet_cull_prep");
      gpu::bind_pso(commands, get_pipeline(Pipeline::MeshletCullPrep));
      const auto root = scratch.allocate_root<MeshletCullPrepPassRoot>();
      FATAL_IF(!root.cpu, "No room for meshlet cull prep root");
      *root.cpu = MeshletCullPrepPassRoot{
          .output_dispatch = meshlet_cull_output.range.gpu,
          .instance_cull_visible_count_output = instance_cull_output.range.gpu,
          .meshlet_cull_dispatch = meshlet_cull_dispatch_params.range.gpu,
      };
      gpu::dispatch(commands, root.gpu, {1, 1, 1});
    }

    gpu::barrier(commands, Stage::compute, Access::shader_write, Stage::compute,
                 Access::shader_read | Access::shader_write);

    Allocation<MeshletWorkItem> meshlet_work_items_alloc{};

    {
      SCOPED_GPU_TIMESTAMP(frame.timestamps, commands, "meshlet_cull");
      gpu::bind_pso(commands, get_pipeline(Pipeline::MeshletCull));
      const auto root = scratch.allocate_root<MeshletCullPassRoot>();
      FATAL_IF(!root.cpu, "No room for meshlet cull root");
      ASSERT(!resident_models_.empty(), "No resident models");
      // TODO: none of this bs
      meshlet_work_items_alloc =
          frame_gpu_allocator.allocate<MeshletWorkItem>(resident_models_[0]->meshlet_work_item_cnt);

      *root.cpu = MeshletCullPassRoot{
          .instances = resident_models_.front()->geometry_alloc.instance_datas.range.gpu,
          .meshlet_ranges = meshlet_range_buf.range.gpu,
          .meshes = resident_models_.front()->geometry_alloc.meshes.range.gpu,
          .output_work_items = meshlet_work_items_alloc.range.gpu,
          .output_dispatch = meshlet_cull_output.range.gpu,
      };
      gpu::dispatch_indirect(commands, root.gpu,
                             gpu::gpu_range(meshlet_cull_dispatch_params.range));
    }

    gpu::barrier(commands, Stage::compute, Access::shader_write, Stage::indirect | Stage::mesh,
                 Access::indirect_read | Access::shader_read);

    gpu::barrier(commands, Stage::fragment | Stage::depth_stencil_tests,
                 Access::shader_read | Access::depth_stencil_write,
                 Stage::color_output | Stage::depth_stencil_tests,
                 Access::color_write | Access::depth_stencil_write);
    {
      SCOPED_GPU_TIMESTAMP(frame.timestamps, commands, "forward");
      gpu::begin_render_pass(commands, {.colors = {{.render_view = color_,
                                                    .load = gpu::LoadOp::clear,
                                                    .clear = {0.1f, 0.2f, 0.2f, 1.f}}},
                                        .depth = {.render_view = depth_,
                                                  .load = gpu::LoadOp::clear,
                                                  .store = gpu::StoreOp::discard}});
      gpu::set_depth_stencil(
          commands,
          {.depth_test = true, .depth_write = true, .depth_compare = gpu::CompareOp::less});
      gpu::bind_pso(commands, get_pipeline(Pipeline::Forward2));
      draw_static_models(commands, scratch, math::mul(projection, view), meshlet_cull_output.range,
                         meshlet_work_items_alloc.range);
      gpu::end_render_pass(commands);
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
      *root.cpu = {.mult = 1.f, .tex = scene_color_.sampled_index().value()};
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
                                  gpu::GpuCpuRange<MeshletWorkItem> work_items) const {
  const auto root = scratch.allocate_root<Meshlet2PassRoot>();
  FATAL_IF(!root.cpu, "No room for mesh root");
  FATAL_IF(resident_models_.empty(), "No resident models");
  const auto& model = *resident_models_.front();

  *root.cpu = Meshlet2PassRoot{
      .view_proj = view_projection,
      .materials = reinterpret_cast<const MaterialGPUData*>(material_mgr_.material_heap_.range.gpu),
      .meshlet_work_items = work_items.gpu,
      .instances = model.geometry_alloc.instance_datas.range.gpu,
      .meshes = model.geometry_alloc.meshes.range.gpu,
  };

  gpu::draw_meshlets_indirect(commands, root.gpu, gpu::gpu_range(draw_buf));
}

void Renderer::on_imgui() const {
  ImGui::Text("%s  %u x %u", "Task / mesh", extent_.x, extent_.y);
  size_t mesh_instances{};
  size_t meshlet_candidates{};
  for (const auto& model : resident_models_) {
    mesh_instances += model->mesh_instance_count;
    meshlet_candidates += model->meshlet_work_item_cnt;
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
