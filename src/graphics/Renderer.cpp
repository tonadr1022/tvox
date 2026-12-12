#include "Renderer.hpp"
#include "Artifacts.hpp"
#include "ModelLoad.hpp"
#include "NoGraphicsAPI/NoGraphicsAPI.hpp"
#include "NoGraphicsAPI/types.h"
#include "NoGraphicsAPIUtility/bump_allocator.hpp"
#include "NoGraphicsAPIUtility/upload_queue.hpp"
#include "SDL3/SDL_error.h"
#include "SDL3/SDL_metal.h"
#include "core/Assert.hpp"
#include "core/FileIo.hpp"
#include "core/Logger.hpp"
#include "debug/ImGuiRenderer.hpp"
#include "debug/MetalHud.hpp"
#include "glm/trigonometric.hpp"
#include "meshlet_pass_shared.h"
#include "post_process_shared.h"
#include <cstddef>
#include <expected>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <imgui.h>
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
    auto code = core::read_binary_file(artifact.path);
    FATAL_IF(!code, "{}", code.error());
    bytes = std::move(*code);
    stage = {.code = {bytes.data(), bytes.size()},
             .entry_point = artifact.entry,
             .threadgroup_size = {threads, 1, 1}};
  }
};
} // namespace

void Renderer::create_graphics_pipelines() {
  auto& forward = pipelines_[static_cast<size_t>(Pipeline::Forward)];
  auto& post_process = pipelines_[static_cast<size_t>(Pipeline::PostProcess)];
  auto& imgui = pipelines_[static_cast<size_t>(Pipeline::ImGui)];
  if (use_mesh_shaders_) {
    forward = gpu::create_mesh_pso(
        device_, {.task = StageCode(shaders::meshlet_amplification, MESHLET_TASK_GROUP_SIZE).stage,
                  .mesh = StageCode(shaders::meshlet_mesh, MESHLET_TASK_GROUP_SIZE).stage,
                  .fragment = StageCode(shaders::meshlet_fragment).stage,
                  .color_targets = {{.format = scene_format}},
                  .depth_format = depth_format});
    if (!forward) {
      LWARN("Mesh pipeline unavailable, using indexed geometry");
      use_mesh_shaders_ = false;
    }
  }
  if (!use_mesh_shaders_) {
    forward =
        gpu::create_graphics_pso(device_, {.vertex = StageCode(shaders::basic_tri_vertex).stage,
                                           .fragment = StageCode(shaders::basic_tri_fragment).stage,
                                           .color_targets = {{.format = scene_format}},
                                           .depth_format = depth_format});
  }
  FATAL_IF(!forward, "Cannot create forward pipeline");
  post_process = gpu::create_graphics_pso(
      device_, {.vertex = StageCode(shaders::post_process_vertex).stage,
                .fragment = StageCode(shaders::post_process_fragment).stage,
                .color_targets = {{.format = display_format}}});
  FATAL_IF(!post_process, "Cannot create post process pipeline");
  using enum gpu::BlendFactor;
  imgui = gpu::create_graphics_pso(
      device_, {.vertex = StageCode(shaders::imgui_vertex).stage,
                .fragment = StageCode(shaders::imgui_fragment).stage,
                .color_targets = {{.format = display_format,
                                   .blend = {.enabled = true,
                                             .color = {source_alpha, one_minus_source_alpha},
                                             .alpha = {one, one_minus_source_alpha}}}}});
  FATAL_IF(!imgui, "Cannot create ImGui pipeline");
}

std::expected<void, std::string> Renderer::init(const InitInfo& info) {
  const auto model = load_static_gltf_model(info.model_path);
  if (!model) {
    return std::unexpected(model.error());
  }
#ifndef __AAPLE__
  FATAL("TODO support linux windows when adding vulkan support");
#endif
  view_ = SDL_Metal_CreateView(info.window);
  FATAL_IF(!view_, "Cannot create SDL Metal view: {}", SDL_GetError());
  const auto device_init =
      gpu::create_device({.window = SDL_Metal_GetLayer(view_), .swapchain_format = display_format});
  device_ = device_init.device;
  FATAL_IF(!device_, "NoGraphicsAPI device creation failed ({})",
           static_cast<int>(device_init.error));
  latest_timeline_pt_.semaphore = gpu::create_timeline_semaphore(device_);
  FATAL_IF(!latest_timeline_pt_.semaphore, "Cannot create frame timeline");
  for (auto& frame : frames_) {
    frame.pool = gpu::create_command_pool(device_);
    frame.scratch = gpu::create_gpu_heap(device_, static_cast<uint64>(10 * 1024 * 1024));
    FATAL_IF(!frame.pool || !frame.scratch.owner, "Cannot allocate frame resources");
  }
  use_mesh_shaders_ = info.enable_mesh_shaders;
  create_graphics_pipelines();
  imgui_ui_.init(info.window);
  gpu::UploadQueue uploads(device_);
  FATAL_IF(!uploads.valid(), "Cannot create staging queue");
  if (auto result = sampled_textures_.initialize_and_upload(
          device_, frames_[0].pool, latest_timeline_pt_, uploads, get_or_create_imgui_font_atlas(),
          model->images);
      !result) {
    return result;
  }
  upload_static_model(uploads, *model);
  uploads.wait();
  gpu::wait_timeline(latest_timeline_pt_);
  LINFO("{} | {} | {} | {} draws, {} candidates", gpu::get_device_caps(device_).device_name,
        info.model_path.string(), use_mesh_shaders_ ? "task/mesh" : "indexed",
        resident_.draws.size(), resident_.data.candidate_count);
  return {};
}

void Renderer::release_render_target_textures() {
  if (!color_) {
    return;
  }
  gpu::destroy_render_view(color_);
  gpu::destroy_render_view(depth_);
  render_targets_.destroy();
  color_ = depth_ = nullptr;
  extent_ = {};
}

void Renderer::resize_render_target_textures(gpu::CommandBuffer* commands, gpu::uint32x2 extent) {
  if (color_) {
    gpu::wait_timeline(latest_timeline_pt_);
    release_render_target_textures();
  }
  const gpu::uint32x3 size{extent.x, extent.y, 1};
  const gpu::TextureDesc descriptions[] = {
      {.extent = size,
       .format = scene_format,
       .usage = gpu::TextureUsage::color_attachment | gpu::TextureUsage::sampled},
      {.extent = size,
       .format = depth_format,
       .usage = gpu::TextureUsage::depth_stencil_attachment}};
  render_targets_.init(device_, commands, descriptions);
  color_ = gpu::create_render_view(render_targets_[0]);
  depth_ = gpu::create_render_view(render_targets_[1]);
  FATAL_IF(!color_ || !depth_, "Cannot create render views");
  gpu::write_texture_descriptor(sampled_textures_.descriptors, SampledTextureHeap::scene_color,
                                render_targets_[0], gpu::TextureDescriptorType::sampled);
  extent_ = extent;
}

bool Renderer::render_frame(const CameraInfo& camera) {
  auto& frame = frames_[frame_index_];
  // Wait before resetting the pool or overwriting scratch data the GPU may still be reading.
  if (frame.completion.value) {
    gpu::wait_timeline(frame.completion);
  }
  gpu::reset_command_pool(frame.pool);
  gpu::BumpAllocator scratch(frame.scratch.range, gpu::get_device_caps(device_).root_alignment);
  auto* commands = gpu::begin_commands(frame.pool);
  const auto drawable = gpu::acquire(commands);
  if (!drawable.render_view) {
    return false;
  }
  if (drawable.extent.x != extent_.x || drawable.extent.y != extent_.y) {
    resize_render_target_textures(commands, drawable.extent);
  }

  imgui_ui_.begin_frame();
  ImGui::SetNextWindowPos({12, 12}, ImGuiCond_FirstUseEver);
  if (ImGui::Begin("TVox", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::Text("%s  %u x %u", use_mesh_shaders_ ? "Task / mesh" : "Indexed", extent_.x, extent_.y);
    ImGui::Text("%zu instances, %u meshlet candidates", resident_.draws.size(),
                resident_.data.candidate_count);
    ImGui::Text("%.1f FPS", ImGui::GetIO().Framerate);
    draw_metal_hud_toggle(view_);
  }
  ImGui::End();
  imgui_ui_.end_frame();

  auto projection = glm::perspectiveRH_ZO(
      glm::radians(70.f), static_cast<float>(extent_.x) / static_cast<float>(extent_.y), 0.1f,
      2000.f);
  projection[1][1] *= -1.f;
  const auto view =
      glm::lookAtRH(camera.position, camera.position + camera.forward, glm::vec3(0, 1, 0));

  gpu::set_texture_descriptor_heap(commands, sampled_textures_.descriptors);
  gpu::set_sampler_descriptor_heap(commands, sampled_textures_.samplers);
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
  draw_static_model(commands, scratch, projection * view);
  gpu::end_render_pass(commands);

  gpu::barrier(commands, Stage::color_output, Access::color_write, Stage::fragment,
               Access::shader_read);
  gpu::begin_render_pass(
      commands, {.colors = {{.render_view = drawable.render_view, .load = gpu::LoadOp::discard}}});
  gpu::bind_pso(commands, get_pipeline(Pipeline::PostProcess));
  const auto root = scratch.allocate_root<PostProcessRoot>();
  FATAL_IF(!root.cpu, "No room for post process root");
  *root.cpu = {.mult = 1.f, .tex = SampledTextureHeap::scene_color};
  gpu::draw(commands, root.gpu, 3);
  draw_imgui(commands, get_pipeline(Pipeline::ImGui), scratch, extent_);
  gpu::end_render_pass(commands);
  gpu::end_commands(commands);
  ++latest_timeline_pt_.value;
  gpu::submit_and_present(device_, {.commands = {commands}, .completion = latest_timeline_pt_});
  frame.completion = latest_timeline_pt_;
  frame_index_ = (frame_index_ + 1) % frames_.size();
  return true;
}

Renderer::~Renderer() {
  shutdown();
}
void Renderer::shutdown() {
  if (!device_) {
    return;
  }
  gpu::wait_idle(device_);
  imgui_ui_.shutdown();
  for (const auto& frame : frames_) {
    gpu::destroy_command_pool(frame.pool);
    gpu::destroy_gpu_heap(frame.scratch);
  }
  for (auto* pipeline : pipelines_) {
    gpu::destroy_pso(pipeline);
  }
  sampled_textures_.destroy();
  release_render_target_textures();
  gpu::destroy_gpu_heap(resident_.geometry);
  gpu::destroy_timeline_semaphore(latest_timeline_pt_.semaphore);
  gpu::destroy_device(device_);
  device_ = nullptr;
  SDL_Metal_DestroyView(view_);
}
} // namespace gfx
