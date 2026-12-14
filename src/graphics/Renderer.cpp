#include "Renderer.hpp"
#include "ModelLoad.hpp"
#include "NoGraphicsAPI/NoGraphicsAPI.hpp"
#include "NoGraphicsAPI/types.h"
#include "NoGraphicsAPIUtility/bump_allocator.hpp"
#include "NoGraphicsAPIUtility/delete_queue.hpp"
#include "NoGraphicsAPIUtility/upload_queue.hpp"
#include "ShaderPackage.hpp"
#include "core/Assert.hpp"
#include "core/Logger.hpp"
#include "debug/ImGuiRenderer.hpp"
#include "glm/trigonometric.hpp"
#include "meshlet_pass_shared.h"
#include "post_process_shared.h"
#include <algorithm>
#include <cstddef>
#include <expected>
#include <format>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <imgui.h>
#include <map>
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

struct PipelineShader {
  std::string_view id;
  std::string_view stage;
  uint32 threads = 1;
};
} // namespace

void Renderer::DestroyPipeline::operator()(gpu::PSO* pipeline) const {
  gpu::destroy_pso(pipeline);
}

Renderer::Pipelines Renderer::create_graphics_pipelines(const ShaderPackage& shaders,
                                                        const ShaderPackage* previous) {
  Pipelines pipelines;
  const auto build = [&](Pipeline id, std::string_view name, auto create, auto... inputs) {
    if (previous && (shaders.has_same_shader(*previous, inputs.id) && ...)) {
      return;
    }
    // ShaderCode owns the stage data until the synchronous PSO creation call returns.
    auto* pipeline = create(shaders.load(inputs.id, inputs.stage, inputs.threads).stage()...);
    if (!pipeline) {
      throw std::runtime_error(std::format("Failed to create pipeline {}", name));
    }
    pipelines[static_cast<size_t>(id)].reset(pipeline);
    LINFO("Created pipeline {}", name);
  };

  build(
      Pipeline::Forward, "Forward",
      [this](gpu::ShaderStage task, gpu::ShaderStage mesh, gpu::ShaderStage fragment) {
        return gpu::create_mesh_pso(device_, {.task = task,
                                              .mesh = mesh,
                                              .fragment = fragment,
                                              .color_targets = {{.format = scene_format}},
                                              .depth_format = depth_format});
      },
      PipelineShader{"meshlet:task_main", "amplification", MESHLET_TASK_GROUP_SIZE},
      PipelineShader{"meshlet:mesh_main", "mesh", MESHLET_TASK_GROUP_SIZE},
      PipelineShader{"meshlet:fs_main", "fragment"});
  build(
      Pipeline::PostProcess, "PostProcess",
      [this](gpu::ShaderStage vertex, gpu::ShaderStage fragment) {
        return gpu::create_graphics_pso(device_, {.vertex = vertex,
                                                  .fragment = fragment,
                                                  .color_targets = {{.format = display_format}}});
      },
      PipelineShader{"post_process:vs_main", "vertex"},
      PipelineShader{"post_process:fs_main", "fragment"});
  build(
      Pipeline::ImGui, "ImGui",
      [this](gpu::ShaderStage vertex, gpu::ShaderStage fragment) {
        using enum gpu::BlendFactor;
        return gpu::create_graphics_pso(
            device_, {.vertex = vertex,
                      .fragment = fragment,
                      .color_targets = {{.format = display_format,
                                         .blend = {.enabled = true,
                                                   .color = {source_alpha, one_minus_source_alpha},
                                                   .alpha = {one, one_minus_source_alpha}}}}});
      },
      PipelineShader{"imgui:vs_main", "vertex"}, PipelineShader{"imgui:fs_main", "fragment"});
  return pipelines;
}

#ifdef TVOX_SOURCE_DIR
void Renderer::reload_graphics_pipelines(ShaderPackage shaders) {
  try {
    auto replacements = create_graphics_pipelines(shaders, &shader_package_);
    const auto count =
        std::ranges::count_if(replacements, [](const auto& pso) { return pso != nullptr; });
    if (count == 0) {
      shader_package_ = std::move(shaders);
      LINFO("Shader pipelines are already up to date");
      return;
    }
    gpu::wait_idle(device_);
    for (size_t i = 0; i < replacements.size(); ++i) {
      if (replacements[i]) {
        pipelines_[i] = std::move(replacements[i]);
      }
    }
    shader_package_ = std::move(shaders);
    LINFO("Reloaded {} shader pipelines", count);
  } catch (const std::exception& error) {
    LERROR("Cannot reload shaders: {}. Keeping the current shaders", error.what());
  }
}
#endif

Renderer::Renderer(const InitInfo& info)
    : device_(info.device),
      latest_timeline_pt_({.semaphore = gpu::create_timeline_semaphore(info.device)}),
      delete_queue_(latest_timeline_pt_.semaphore, 2 * static_cast<uint32>(frames_.size()))
#ifdef TVOX_SOURCE_DIR
      ,
      shader_package_(info.shaders)
#endif
{
#ifndef __APPLE__
  FATAL("TODO support linux windows when adding vulkan support");
#endif
  FATAL_IF(gpu::get_device_caps(device_).timestamp_period_ns == 0,
           "NoGraphicsAPI device does not support timestamps, cannot measure GPU frame time");

  for (auto& frame : frames_) {
    frame.pool = gpu::create_command_pool(device_);
    frame.scratch = gpu::create_gpu_heap(device_, static_cast<uint64>(10 * 1024 * 1024));
    FATAL_IF(!frame.pool || !frame.scratch.owner, "Cannot allocate frame resources");
  }

  pipelines_ = create_graphics_pipelines(info.shaders);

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
  std::map<std::filesystem::path, std::vector<glm::vec3>> positions_by_model;
  for (const auto& instance : instances) {
    positions_by_model[instance.model_path].push_back(instance.position);
  }

  std::vector<std::unique_ptr<ResidentModel>> models;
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
    auto& resident = *models.emplace_back(std::make_unique<ResidentModel>());
    resident.images.reserve(model->images.size());
    for (const auto& image : model->images) {
      auto texture = image_uploads.upload(
          image.path, {.format = gpu::Format::rgba8_unorm, .mipmaps = MipGeneration::FullChain});
      if (!texture) {
        return std::unexpected{std::format("{}: {}", image.path.string(), texture.error())};
      }
      resident.images.push_back(std::move(*texture));
    }
    upload_static_model(upload_queue, resident, *model, positions);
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
  stats_.last_frame_time_ms = 0;
  // Wait before resetting the pool or overwriting scratch data the GPU may still be reading.
  if (frame.completion.value) {
    gpu::wait_timeline(frame.completion);
    { // read timestamps back
      gpu::read_timestamps(frame.pool);
      const auto begin = frame.timestamps[0];
      const auto end = frame.timestamps[1];
      constexpr double ns_per_ms = 1'000'000.0;
      // Unsupported queues leave both destinations at their initial values.
      if (begin != 0 || end != 0) {
        stats_.last_frame_time_ms = static_cast<double>(end - begin) *
                                    gpu::get_device_caps(device_).timestamp_period_ns / ns_per_ms;
      }
      memset(&frame.timestamps, 0, sizeof(frame.timestamps));
    }

    frame.completion = {};
  }

  delete_queue_.tick();
  gpu::reset_command_pool(frame.pool);
  gpu::BumpAllocator scratch(frame.scratch.range, gpu::get_device_caps(device_).root_alignment);
  auto* commands = gpu::begin_commands(frame.pool);
  const auto drawable = gpu::acquire(commands);
  if (!drawable.render_view) {
    return false;
  }
  if (gpu::get_device_caps(device_).timestamp_period_ns > 0.0) {
    gpu::write_timestamp(commands, &frame.timestamps[0]);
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

  auto projection = glm::perspectiveRH_ZO(
      glm::radians(70.f), static_cast<float>(extent_.x) / static_cast<float>(extent_.y), 0.1f,
      2000.f);
  projection[1][1] *= -1.f;
  const auto view =
      glm::lookAtRH(camera.position, camera.position + camera.forward, glm::vec3(0, 1, 0));

  const auto imgui_textures = update_imgui_textures();
  if (!imgui_textures) {
    LWARN("Cannot update ImGui textures: {}", imgui_textures.error());
  }

  textures_.bind_sampled_heap(commands);
  gpu::set_sampler_descriptor_heap(commands, samplers_);
  using gpu::Access;
  using gpu::Stage;
  gpu::barrier(commands, Stage::fragment | Stage::depth_stencil_tests,
               Access::shader_read | Access::depth_stencil_write,
               Stage::color_output | Stage::depth_stencil_tests,
               Access::color_write | Access::depth_stencil_write);
  gpu::begin_render_pass(commands, {.colors = {{.render_view = color_,
                                                .load = gpu::LoadOp::clear,
                                                .clear = {0.1f, 0.2f, 0.2f, 1.f}}},
                                    .depth = {.render_view = depth_,
                                              .load = gpu::LoadOp::clear,
                                              .store = gpu::StoreOp::discard}});
  gpu::set_depth_stencil(
      commands, {.depth_test = true, .depth_write = true, .depth_compare = gpu::CompareOp::less});
  gpu::bind_pso(commands, get_pipeline(Pipeline::Forward));
  draw_static_models(commands, scratch, projection * view);
  gpu::end_render_pass(commands);

  gpu::barrier(commands, Stage::color_output, Access::color_write, Stage::fragment,
               Access::shader_read);
  gpu::begin_render_pass(
      commands, {.colors = {{.render_view = drawable.render_view, .load = gpu::LoadOp::discard}}});
  gpu::bind_pso(commands, get_pipeline(Pipeline::PostProcess));
  const auto root = scratch.allocate_root<PostProcessRoot>();
  FATAL_IF(!root.cpu, "No room for post process root");
  *root.cpu = {.mult = 1.f, .tex = scene_color_.sampled_index().value()};
  gpu::draw(commands, root.gpu, 3);
  if (imgui_textures) {
    draw_imgui(commands, get_pipeline(Pipeline::ImGui), scratch, extent_);
  }
  gpu::end_render_pass(commands);
  present(commands, frame);
  return true;
}

void Renderer::on_imgui() {
  ImGui::SetNextWindowPos({12, 12}, ImGuiCond_FirstUseEver);
  if (ImGui::Begin("TVox", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::Text("%s  %u x %u", "Task / mesh", extent_.x, extent_.y);
    size_t mesh_instances{};
    size_t meshlet_candidates{};
    for (const auto& model : resident_models_) {
      mesh_instances += model->mesh_instance_count;
      meshlet_candidates += model->data.candidate_count;
    }
    ImGui::Text("%zu mesh instances, %zu meshlet candidates", mesh_instances, meshlet_candidates);
    ImGui::Text("%.1f FPS", ImGui::GetIO().Framerate);
    ImGui::Text("GPU frame %.2f ms", stats_.last_frame_time_ms);
  }
  ImGui::End();
}

void Renderer::present(gpu::CommandBuffer* commands, Frame& frame) {
  gpu::write_timestamp(commands, &frame.timestamps[1]);
  gpu::end_commands(commands);
  ++latest_timeline_pt_.value;
  gpu::submit_and_present(device_, {.commands = {commands}, .completion = latest_timeline_pt_});
  frame.completion = latest_timeline_pt_;
  frame_index_ = (frame_index_ + 1) % frames_.size();
}

} // namespace gfx
