#include "Renderer.hpp"
#include "Artifacts.hpp"
#include "ModelLoad.hpp"
#include "NoGraphicsAPI/NoGraphicsAPI.hpp"
#include "NoGraphicsAPI/types.h"
#include "NoGraphicsAPIUtility/bump_allocator.hpp"
#include "NoGraphicsAPIUtility/delete_queue.hpp"
#include "NoGraphicsAPIUtility/upload_queue.hpp"
#include "core/Assert.hpp"
#include "core/FileIo.hpp"
#include "core/Logger.hpp"
#include "debug/ImGuiRenderer.hpp"
#include "glm/trigonometric.hpp"
#include "meshlet_pass_shared.h"
#include "post_process_shared.h"
#include <cstddef>
#include <expected>
#include <format>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <imgui.h>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace gfx {
namespace {
constexpr auto scene_format = gpu::Format::rgba32_float;
constexpr auto depth_format = gpu::Format::d32_float;
constexpr auto display_format = gpu::Format::bgra8_unorm;

struct StageCode {
  std::vector<std::byte> bytes;
  gpu::ShaderStage stage;
  explicit StageCode(shaders::Artifact artifact, uint32 threads = 1) {
    auto code = core::read_binary_file(core::resource_path(artifact.path));
    FATAL_IF(!code, "{}", code.error());
    bytes = std::move(*code);
    stage = {.code = {bytes.data(), bytes.size()},
             .entry_point = artifact.entry,
             .threadgroup_size = {threads, 1, 1}};
  }
};
} // namespace

void Renderer::create_graphics_pipelines() {
  using enum gpu::BlendFactor;

#define CREATE_MESH_PIPELINE(name, ...)                                                            \
  do {                                                                                             \
    auto& pipe = pipelines_[static_cast<uint32>(Pipeline::name)];                                  \
    pipe = gpu::create_mesh_pso(device_, __VA_ARGS__);                                             \
    FATAL_IF(!pipe, "Failed to create mesh pipeline {}", #name);                                   \
    LINFO("Created mesh pipeline {}", #name);                                                      \
  } while (0)

#define CREATE_GRAPHCIS_PIPELINE(name, ...)                                                        \
  do {                                                                                             \
    auto& pipe = pipelines_[static_cast<uint32>(Pipeline::name)];                                  \
    pipe = gpu::create_graphics_pso(device_, __VA_ARGS__);                                         \
    FATAL_IF(!pipe, "Failed to create graphics pipeline {}", #name);                               \
    LINFO("Created graphics pipeline {}", #name);                                                  \
  } while (0)

  CREATE_MESH_PIPELINE(
      Forward, {
                   .task = StageCode(shaders::meshlet_amplification, MESHLET_TASK_GROUP_SIZE).stage,
                   .mesh = StageCode(shaders::meshlet_mesh, MESHLET_TASK_GROUP_SIZE).stage,
                   .fragment = StageCode(shaders::meshlet_fragment).stage,
                   .color_targets = {{.format = scene_format}},
                   .depth_format = depth_format,
               });

  CREATE_GRAPHCIS_PIPELINE(PostProcess,
                           {.vertex = StageCode(shaders::post_process_vertex).stage,
                            .fragment = StageCode(shaders::post_process_fragment).stage,
                            .color_targets = {{.format = display_format}}});
  CREATE_GRAPHCIS_PIPELINE(
      ImGui, {.vertex = StageCode(shaders::imgui_vertex).stage,
              .fragment = StageCode(shaders::imgui_fragment).stage,
              .color_targets = {{.format = display_format,
                                 .blend = {.enabled = true,
                                           .color = {source_alpha, one_minus_source_alpha},
                                           .alpha = {one, one_minus_source_alpha}}}}});

#undef CREATE_GRAPHCIS_PIPELINE
#undef CREATE_MESH_PIPELINE
}

Renderer::Renderer(const InitInfo& info)
    : device_(info.device),
      latest_timeline_pt_({.semaphore = gpu::create_timeline_semaphore(info.device)}),
      delete_queue_(latest_timeline_pt_.semaphore, 2 * static_cast<uint32>(frames_.size())) {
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

  create_graphics_pipelines();

  imgui_ui_.init(info.window);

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

  imgui_ui_.shutdown();
  for (auto& frame : frames_) {
    gpu::destroy_command_pool(frame.pool);
    gpu::destroy_gpu_heap(frame.scratch);
    frame = {};
  }
  for (auto*& pipeline : pipelines_) {
    gpu::destroy_pso(std::exchange(pipeline, nullptr));
  }
  gpu::destroy_render_view(std::exchange(color_, nullptr));
  gpu::destroy_render_view(std::exchange(depth_, nullptr));
  scene_color_ = {};
  scene_depth_ = {};
  imgui_font_atlas_ = {};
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
  Texture font;
  gpu::UploadQueue upload_queue{device_};
  if (!upload_queue.valid()) {
    return std::unexpected{"Cannot create upload queue"};
  }
  TextureUploadBatch image_uploads{textures_, upload_queue};
  if (!imgui_font_atlas_.native()) {
    auto imgui_font = image_uploads.upload(get_or_create_imgui_font_atlas());
    if (!imgui_font) {
      return std::unexpected{std::move(imgui_font.error())};
    }
    font = std::move(*imgui_font);
  }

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
  if (font.native()) {
    imgui_font_atlas_ = std::move(font);
    set_imgui_font_atlas_binding(imgui_font_atlas_.sampled_index().value());
  }
  LINFO("Scene loaded (instances={}, unique models={})", instances.size(), resident_models_.size());
  return {};
}

bool Renderer::render_frame(const CameraInfo& camera) {
  auto& frame = frames_[frame_index_];
  double gpu_frame_time_ms = 0;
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
        gpu_frame_time_ms = static_cast<double>(end - begin) *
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

  imgui_ui_.begin_frame();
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
    ImGui::Text("GPU frame %.2f ms", gpu_frame_time_ms);
  }
  ImGui::End();
  imgui_ui_.end_frame();

  auto projection = glm::perspectiveRH_ZO(
      glm::radians(70.f), static_cast<float>(extent_.x) / static_cast<float>(extent_.y), 0.1f,
      2000.f);
  projection[1][1] *= -1.f;
  const auto view =
      glm::lookAtRH(camera.position, camera.position + camera.forward, glm::vec3(0, 1, 0));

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
  draw_imgui(commands, get_pipeline(Pipeline::ImGui), scratch, extent_);
  gpu::end_render_pass(commands);
  present(commands, frame);
  return true;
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
