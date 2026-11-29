#include "Renderer.hpp"

#include "basic_shared.h"
#include "forward_pass_shared.h"

#include "core/Logger.hpp"
#include "glm/ext/matrix_clip_space.hpp"
#include "glm/ext/matrix_transform.hpp"
#include "graphics/ModelLoad.hpp"
#include "graphics/rhi/CmdEncoder.hpp"
#include "graphics/rhi/Device.hpp"
#include "graphics/rhi/Graphics.hpp"
#include "graphics/rhi/ShaderType.hpp"
#include "graphics/shaders/TechniqueRegistry.hpp"
#include "instance_data_shared.h"
#include "post_process_shared.h"
#include "util/StopWatch.hpp"
#include <cstddef>
#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

#include <SDL3/SDL.h>
#include <SDL3/SDL_video.h>

namespace gfx {

using namespace rhi;

namespace {

const ShaderTechniqueDesc::StageDesc* find_stage(const ShaderTechniqueDesc& tech,
                                                 ShaderType stage) {
  for (const ShaderTechniqueDesc::StageDesc& desc : tech.stages) {
    if (desc.stage == stage) {
      return &desc;
    }
  }
  return nullptr;
}

} // namespace

Renderer::Renderer() = default;
Renderer::~Renderer() = default;

void Renderer::init(const InitInfo& info) {
  window_ = info.window;

  device_ = make_device();
  device_->init({
      .desired_generic_queue_count = 1,
      .desired_compute_only_queue_count = 0,
      .desired_copy_only_queue_count = 1,
  });

  all_vertices_buf_.emplace(*device_, 1024 * 1024 * 10);
  instance_data_buf_.emplace(*device_, 1024 * 10);
  mesh_data_buf_.emplace(*device_, 1024 * 10);
  material_data_buf_.emplace(*device_, 1024);

  upload_queue_.init(device_.get(), 128ull * 1024 * 1024, 10);

  texture_descriptor_index_allocator_.init(
      512); // TODO: don't hardcode this. might need to make desc heap public

  device_->create_timeline_semaphore(latest_completion_sema_.sema);

  {
    int w{}, h{};
    SDL_GetWindowSize(window_, &w, &h);
    device_->create_swapchain(
        {.width = static_cast<uint32_t>(w), .height = static_cast<uint32_t>(h)}, window_,
        swapchain_);
    recreate_textures();
  }

  FATAL_IF(info.shader_root.empty(), "shader_root is empty");
  FATAL_IF(info.cache_root.empty(), "cache_root is empty");
  shader_cache_.emplace(ShaderCache::CacheRoots{
      .shader_root = info.shader_root,
      .cache_root = info.cache_root,
  });

  reload_shaders();

  for (auto& cmd_pool : cmd_pools_) {
    device_->create_cmd_pool(cmd_pool, 0);
  }

  {
    StopwatchStdout sw{"loaded model in:"};
    // models_.emplace_back(
    //     load_model(*device_, upload_queue_, texture_descriptor_index_allocator_,
    //                "/Users/tony/personal/tvox/resources/models/Cube/glTF/Cube.gltf"));
    models_.emplace_back(load_model(*device_, upload_queue_, texture_descriptor_index_allocator_,
                                    "/Users/tony/models3/Models/Sponza/glTF/Sponza.gltf"));
    auto& model = models_.back();
    {
      std::vector<MeshGPUData> mesh_gpu_datas;
      mesh_gpu_datas.reserve(model.meshes.size());
      for (const auto& mesh : model.meshes) {
        mesh_gpu_datas.emplace_back(MeshGPUData{.material_id = mesh.material_idx});
      }

      auto mesh_alloc = mesh_data_buf_->allocate(upload_queue_, mesh_gpu_datas);
    }
    {
      std::vector<MaterialGPUData> material_gpu_datas;
      material_gpu_datas.reserve(model.materials.size());
      for (const auto& material : model.materials) {
        material_gpu_datas.emplace_back(MaterialGPUData{.albedo_idx = material.albedo_idx});
      }
      auto material_alloc = material_data_buf_->allocate(upload_queue_, material_gpu_datas);
    }

    std::vector<InstanceGPUData> instance_gpu_datas;
    for (const auto& node : model.nodes) {
      if (node.mesh_idx == k_invalid_index) {
        continue;
      }
      instance_gpu_datas.emplace_back(InstanceGPUData{
          .position = node.position,
          .scale = node.scale,
          .mesh_id = node.mesh_idx,
      });
    }
    const auto instance_allocation =
        instance_data_buf_->allocate(upload_queue_, instance_gpu_datas);
  }

  for (size_t i = 0; i < k_max_frames_in_flight; i++) {
    device_->create_buffer({.size = 1024ull * 1024 * 10, .memory_type = MemoryType::CpuVisible},
                           frame_scratch_buffers_[i]);
    frame_allocators_[i].emplace(gpu_cpu_range(frame_scratch_buffers_[i]));
  }

  device_->create_buffer({.size = 1024ull * 1024, .memory_type = MemoryType::GpuOnly},
                         test_gpu_allocation_buffer_);
}

void Renderer::render(const CameraInfo& camera) {
  if (latest_completion_sema_.value > frames_in_flight_) {
    device_->wait_timeline_semaphore(latest_completion_sema_.sema,
                                     latest_completion_sema_.value - frames_in_flight_ + 1);
  }

  auto upload_timeline_pt = upload_queue_.flush();

  int w{}, h{};
  SDL_GetWindowSize(window_, &w, &h);
  if (w <= 0 || h <= 0) {
    return;
  }

  {
    // swapchain resize
    if (w != swapchain_.desc.width || h != swapchain_.desc.height) {
      device_->create_swapchain(
          {
              .width = static_cast<uint32_t>(w),
              .height = static_cast<uint32_t>(h),
          },
          window_, swapchain_);
      recreate_textures();
    }
  }

  float aspect = static_cast<float>(w) / static_cast<float>(h);

  glm::mat4 projection_matrix = glm::perspective(glm::radians(70.f), aspect, 0.1f, 2000.f);
  glm::mat4 view_matrix =
      glm::lookAt(camera.position, camera.position + camera.forward, glm::vec3{0, 1, 0});

  size_t frame_in_flight = frame_num_ % frames_in_flight_;
  auto& frame_allocator = frame_allocators_[frame_in_flight];
  frame_allocator->reset();

  device_->reset_cmd_pool(cmd_pools_[frame_in_flight]);
  auto* enc = device_->begin_cmd_encoder(cmd_pools_[frame_in_flight]);

  enc->bind_pipeline(basic_comp_pso_);

  auto compute_root_data = frame_allocator->allocate<BasicRoot>(1);
  *compute_root_data.cpu = BasicRoot{
      .output_result = static_cast<float*>(test_gpu_allocation_buffer_.gpu_ptr),
      .color_x = 1,
  };

  enc->dispatch(compute_root_data.gpu, 1, 1, 1);
  enc->barrier(rhi::Stage::Compute, rhi::Access::ShaderWrite, rhi::Stage::Vertex,
               rhi::Access::ShaderRead);

  {
    auto depth_att = RenderAttInfo::depth_stencil_att({.tex = &depth_att_tex_}, LoadOp::Clear,
                                                      {.depth_stencil = {.depth = 1.f}});
    RenderAttInfo color_atts[] = {
        RenderAttInfo::color_att({.tex = &color_att_tex_}, LoadOp::DontCare,
                                 {.color = glm::vec4{0.1, 0.2, 0.2, 1}}),
    };
    enc->begin_rendering(w, h, color_atts, &depth_att);
    enc->bind_pipeline(basic_);
    enc->set_depth_stencil_state({
        .depth_test_enabled = true,
        .depth_write_enabled = true,
        .depth_compare = CompareOp::Less,
    });
    auto forward_root_data = frame_allocator->allocate<ForwardRoot>(1);
    *forward_root_data.cpu = ForwardRoot{
        .view_proj = glm::transpose(projection_matrix * view_matrix),
        .output_result = static_cast<float*>(test_gpu_allocation_buffer_.gpu_ptr),
        .vertices = all_vertices_buf_->gpu_ptr(),
        .instance_data = instance_data_buf_->gpu_ptr(),
        .mesh_data = mesh_data_buf_->gpu_ptr(),
        .material_data = material_data_buf_->gpu_ptr(),
    };
    for (const auto& instance : instances_) {
      auto& model = models_[instance.model_idx];
      for (const auto& mesh : model.meshes) {
        const auto& material = model.materials[mesh.material_idx];
        enc->draw_indexed(forward_root_data.gpu, mesh.index_count, mesh.index_offset_idx,
                          model.index_buf);
      }
    }
    enc->end_rendering();
    enc->barrier(rhi::Stage::ColorOutput | rhi::Stage::DepthStencilTests,
                 rhi::Access::ColorWrite | rhi::Access::DepthStencilWrite, rhi::Stage::Fragment,
                 rhi::Access::ShaderRead);
  }

  {
    enc->begin_rendering(swapchain_);
    enc->bind_pipeline(post_process_);

    auto post_process_root = frame_allocator->allocate<PostProcessRoot>(1);
    *post_process_root.cpu = PostProcessRoot{
        .mult = 1,
        .tex = color_att_tex_.index,
    };
    enc->draw(post_process_root.gpu, 3, 1, 0, 0);
    enc->end_rendering();
  }

  device_->end_cmd_encoder(enc);

  rhi::CmdEncoder* cmds[] = {enc};

  frame_num_++;
  latest_completion_sema_.value++;

  const rhi::TimelinePoint waits[] = {upload_timeline_pt};
  device_->submit(cmd_pools_[frame_in_flight], cmds, waits, latest_completion_sema_);
}

void Renderer::reload_shaders() {
  const auto stats = shader_cache_->ensure_all();
  LINFO("shader cache: {} compiled, {} up to date, {} failed", stats.compiled, stats.up_to_date,
        stats.failed);
  if (stats.failed > 0) {
    LERROR("shader ensure_all failed: {}", stats.first_error);
    return;
  }

  if (!load_shader(basic_vs_, "basic_tri", ShaderType::Vertex) ||
      !load_shader(basic_fs_, "basic_tri", ShaderType::Fragment) ||
      !load_shader(basic_cs_, "basic", ShaderType::Compute) ||
      !load_shader(post_process_vs_, "post_process", ShaderType::Vertex) ||
      !load_shader(post_process_fs_, "post_process", ShaderType::Fragment)) {
    return;
  }

  device_->create_pipeline({.vertex_shader = &basic_vs_, .fragment_shader = &basic_fs_}, basic_);
  device_->create_pipeline(basic_cs_, basic_comp_pso_);
  device_->create_pipeline(
      {.vertex_shader = &post_process_vs_, .fragment_shader = &post_process_fs_}, post_process_);
}

void Renderer::recreate_textures() {
  int w{}, h{};
  SDL_GetWindowSize(window_, &w, &h);

  auto create_texture = [this](BindlessTexture& texture, const rhi::TextureDesc& desc) {
    device_->create_texture(texture, desc);
    texture.index = texture_descriptor_index_allocator_.alloc();
    device_->write_texture_desc({.texture_type = texture.desc.type}, color_att_tex_, texture.index);
  };

  create_texture(color_att_tex_, {
                                     .width = static_cast<uint32_t>(w),
                                     .height = static_cast<uint32_t>(h),
                                     .depth = 1,
                                     .format = rhi::Format::Rgba32Float,
                                     .usage = TextureUsage::RenderTarget,
                                 });
  create_texture(depth_att_tex_, {
                                     .width = static_cast<uint32_t>(w),
                                     .height = static_cast<uint32_t>(h),
                                     .depth = 1,
                                     .format = rhi::Format::D32Float,
                                     .usage = TextureUsage::RenderTarget,
                                 });
}

bool Renderer::load_shader(Shader& shader, std::string_view technique, ShaderType stage) {
  const ShaderTechniqueDesc* tech = ShaderTechniqueRegistry::find(technique);
  FATAL_IF(!tech, "unknown technique '{}'", technique);

  const ShaderTechniqueDesc::StageDesc* stage_desc = find_stage(*tech, stage);
  if (!stage_desc) {
    LERROR("technique '{}' has no requested stage", technique);
    return false;
  }

  const auto bytes = shader_cache_->load_shader(technique, stage);
  if (!bytes) {
    LERROR("failed to load metallib for {} / {}: {}", technique, stage_desc->entry, bytes.error());
    return false;
  }

  if (!device_->create_shader(stage, bytes->data(), bytes->size(), shader, stage_desc->entry)) {
    LERROR("create_shader failed for {} / {}", technique, stage_desc->entry);
    return false;
  }
  return true;
}

} // namespace gfx
