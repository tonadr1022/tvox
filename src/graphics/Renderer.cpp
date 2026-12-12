#include "Renderer.hpp"
#include "Artifacts.hpp"
#include "ModelLoad.hpp"
#include "core/FileIo.hpp"
#include "core/Logger.hpp"
#include "debug/ImGuiRenderer.hpp"
#include "meshlet_pass_shared.h"
#include "post_process_shared.h"
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <imgui.h>

namespace gfx {
namespace {
constexpr auto scene_format = gpu::Format::rgba32_float;
constexpr auto depth_format = gpu::Format::d32_float;
constexpr auto display_format = gpu::Format::bgra8_unorm;

// Keep the backing storage alive until the synchronous PSO creation call returns.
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

void Renderer::create_pipelines() {
  if (use_mesh_) {
    forward_ = gpu::create_mesh_pso(
        device_, {.task = StageCode(shaders::meshlet_amplification, MESHLET_TASK_GROUP_SIZE).stage,
                  .mesh = StageCode(shaders::meshlet_mesh, MESHLET_TASK_GROUP_SIZE).stage,
                  .fragment = StageCode(shaders::meshlet_fragment).stage,
                  .color_targets = {{.format = scene_format}},
                  .depth_format = depth_format});
    if (!forward_) {
      LWARN("Mesh pipeline unavailable, using indexed geometry");
      use_mesh_ = false;
    }
  }
  if (!use_mesh_) {
    forward_ =
        gpu::create_graphics_pso(device_, {.vertex = StageCode(shaders::basic_tri_vertex).stage,
                                           .fragment = StageCode(shaders::basic_tri_fragment).stage,
                                           .color_targets = {{.format = scene_format}},
                                           .depth_format = depth_format});
  }
  FATAL_IF(!forward_, "Cannot create forward pipeline");
  post_ = gpu::create_graphics_pso(device_,
                                   {.vertex = StageCode(shaders::post_process_vertex).stage,
                                    .fragment = StageCode(shaders::post_process_fragment).stage,
                                    .color_targets = {{.format = display_format}}});
  FATAL_IF(!post_, "Cannot create post process pipeline");
  using enum gpu::BlendFactor;
  ui_ = gpu::create_graphics_pso(
      device_, {.vertex = StageCode(shaders::imgui_vertex).stage,
                .fragment = StageCode(shaders::imgui_fragment).stage,
                .color_targets = {{.format = display_format,
                                   .blend = {.enabled = true,
                                             .color = {source_alpha, one_minus_source_alpha},
                                             .alpha = {one, one_minus_source_alpha}}}}});
  FATAL_IF(!ui_, "Cannot create ImGui pipeline");
}

void Renderer::init(const InitInfo& info) {
  view_ = SDL_Metal_CreateView(info.window);
  FATAL_IF(!view_, "Cannot create SDL Metal view: {}", SDL_GetError());
  auto result =
      gpu::create_device({.window = SDL_Metal_GetLayer(view_), .swapchain_format = display_format});
  device_ = result.device;
  FATAL_IF(!device_, "NoGraphicsAPI device creation failed ({})", static_cast<int>(result.error));
  latest_.semaphore = gpu::create_timeline_semaphore(device_);
  FATAL_IF(!latest_.semaphore, "Cannot create frame timeline");
  for (auto& frame : frames_) {
    frame.pool = gpu::create_command_pool(device_);
    frame.scratch = gpu::create_gpu_heap(device_, 10 * 1024 * 1024);
    FATAL_IF(!frame.pool || !frame.scratch.owner, "Cannot allocate frame resources");
  }
  use_mesh_ = info.enable_mesh_shaders;
  create_pipelines();
  debug_ui_.init(info.window);
  const auto model = load_model(info.scene);
  gpu::UploadQueue uploads(device_);
  FATAL_IF(!uploads.valid(), "Cannot create staging queue");
  sampled_.init(device_, frames_[0].pool, latest_, uploads, imgui_atlas(), model.images);
  upload_scene(uploads, model);
  uploads.wait();
  gpu::wait_timeline(latest_);
  LINFO("{} | {} | {} | {} draws, {} candidates", gpu::get_device_caps(device_).device_name,
        info.scene.string(), use_mesh_ ? "task/mesh" : "indexed", resident_.draws.size(),
        resident_.scene.candidate_count);
}

void Renderer::release_targets() {
  if (!color_) {
    return;
  }
  gpu::destroy_render_view(color_);
  gpu::destroy_render_view(depth_);
  targets_.destroy();
  color_ = depth_ = nullptr;
  extent_ = {};
}

void Renderer::resize(gpu::CommandBuffer* commands, gpu::uint32x2 extent) {
  if (color_) {
    gpu::wait_timeline(latest_);
    release_targets();
  }
  const gpu::uint32x3 size{extent.x, extent.y, 1};
  const gpu::TextureDesc descriptions[] = {
      {.extent = size,
       .format = scene_format,
       .usage = gpu::TextureUsage::color_attachment | gpu::TextureUsage::sampled},
      {.extent = size,
       .format = depth_format,
       .usage = gpu::TextureUsage::depth_stencil_attachment}};
  targets_.init(device_, commands, descriptions);
  color_ = gpu::create_render_view(targets_[0]);
  depth_ = gpu::create_render_view(targets_[1]);
  FATAL_IF(!color_ || !depth_, "Cannot create render views");
  gpu::write_texture_descriptor(sampled_.descriptors, SampledTextures::scene_color, targets_[0],
                                gpu::TextureDescriptorType::sampled);
  extent_ = extent;
}

bool Renderer::render(const CameraInfo& camera) {
  auto& frame = frames_[frame_index_];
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
    resize(commands, drawable.extent);
  }

  debug_ui_.begin_frame();
  ImGui::SetNextWindowPos({12, 12}, ImGuiCond_FirstUseEver);
  if (ImGui::Begin("TVox", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::Text("%s  %u x %u", use_mesh_ ? "Task / mesh" : "Indexed", extent_.x, extent_.y);
    ImGui::Text("%zu instances, %u meshlet candidates", resident_.draws.size(),
                resident_.scene.candidate_count);
    ImGui::Text("%.1f FPS", ImGui::GetIO().Framerate);
  }
  ImGui::End();
  debug_ui_.end_frame();

  auto projection =
      glm::perspectiveRH_ZO(glm::radians(70.f), float(extent_.x) / float(extent_.y), 0.1f, 2000.f);
  projection[1][1] *= -1.f;
  const auto view =
      glm::lookAtRH(camera.position, camera.position + camera.forward, glm::vec3(0, 1, 0));

  gpu::set_texture_descriptor_heap(commands, sampled_.descriptors);
  gpu::set_sampler_descriptor_heap(commands, sampled_.samplers);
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
  gpu::bind_pso(commands, forward_);
  draw_scene(commands, scratch, projection * view);
  gpu::end_render_pass(commands);

  gpu::barrier(commands, Stage::color_output, Access::color_write, Stage::fragment,
               Access::shader_read);
  gpu::begin_render_pass(
      commands, {.colors = {{.render_view = drawable.render_view, .load = gpu::LoadOp::discard}}});
  gpu::bind_pso(commands, post_);
  auto root = scratch.allocate_root<PostProcessRoot>();
  FATAL_IF(!root.cpu, "No room for post process root");
  *root.cpu = {.mult = 1.f, .tex = SampledTextures::scene_color};
  gpu::draw(commands, root.gpu, 3);
  render_imgui(commands, ui_, scratch, extent_);
  gpu::end_render_pass(commands);
  gpu::end_commands(commands);
  ++latest_.value;
  gpu::submit_and_present(device_, {.commands = {commands}, .completion = latest_});
  frame.completion = latest_;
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
  debug_ui_.shutdown();
  for (auto& frame : frames_) {
    gpu::destroy_command_pool(frame.pool);
    gpu::destroy_gpu_heap(frame.scratch);
  }
  gpu::destroy_pso(ui_);
  gpu::destroy_pso(post_);
  gpu::destroy_pso(forward_);
  sampled_.destroy();
  release_targets();
  gpu::destroy_gpu_heap(resident_.geometry);
  gpu::destroy_timeline_semaphore(latest_.semaphore);
  gpu::destroy_device(device_);
  device_ = nullptr;
  SDL_Metal_DestroyView(view_);
}
} // namespace gfx
