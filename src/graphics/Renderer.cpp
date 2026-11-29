#include "Renderer.hpp"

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
#include <array>
#include <cstddef>
#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>
#include <limits>
#include <span>

#include <SDL3/SDL.h>
#include <SDL3/SDL_video.h>

namespace gfx {

using namespace rhi;

namespace {

template <typename T>
void upload_gpu_buffer(rhi::Device& device, UploadQueue& upload_queue, std::vector<T>& data,
                       rhi::Buffer& buffer) {
  static_assert(std::is_trivially_copyable_v<T>);
  const size_t byte_size = std::max(data.size() * sizeof(T), sizeof(T));
  FATAL_IF(
      !device.create_buffer({.size = byte_size, .memory_type = rhi::MemoryType::GpuOnly}, buffer),
      "Failed to create GPU scene buffer");
  if (!data.empty()) {
    upload_queue.upload_to_buffer(
        buffer, 0,
        std::span<std::byte>{reinterpret_cast<std::byte*>(data.data()), data.size() * sizeof(T)});
  }
}

std::array<glm::vec4, 6> make_frustum_planes(const glm::mat4& view_projection) {
  const auto row = [&view_projection](size_t row_idx) {
    return glm::vec4{view_projection[0][row_idx], view_projection[1][row_idx],
                     view_projection[2][row_idx], view_projection[3][row_idx]};
  };
  const glm::vec4 row0 = row(0);
  const glm::vec4 row1 = row(1);
  const glm::vec4 row2 = row(2);
  const glm::vec4 row3 = row(3);
  std::array<glm::vec4, 6> planes{row3 + row0, row3 - row0, row3 + row1,
                                  row3 - row1, row3 + row2, row3 - row2};
  for (glm::vec4& plane : planes) {
    const float normal_length = glm::length(glm::vec3{plane});
    FATAL_IF(normal_length <= 0.0f, "Invalid camera frustum plane");
    plane /= normal_length;
  }
  return planes;
}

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

  mesh_shaders_enabled_ = device_->get_device_caps().mesh_shaders;
  LINFO("mesh shaders: {}", mesh_shaders_enabled_ ? "available" : "unavailable");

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
  }

  std::vector<Vertex> packed_vertices;
  std::vector<uint32_t> packed_indices;
  std::vector<InstanceGPUData> instance_gpu_data;
  std::vector<MeshGPUData> mesh_gpu_data;
  std::vector<MaterialGPUData> material_gpu_data;
  std::vector<MeshletGPUData> meshlet_gpu_data;
  std::vector<uint32_t> meshlet_vertex_data;
  std::vector<MeshletTriangle> meshlet_triangle_data;
  std::vector<MeshletCandidate> meshlet_candidates;

  for (const Model& model : models_) {
    FATAL_IF(packed_vertices.size() > std::numeric_limits<uint32_t>::max() ||
                 packed_indices.size() > std::numeric_limits<uint32_t>::max() ||
                 mesh_gpu_data.size() > std::numeric_limits<uint32_t>::max() ||
                 material_gpu_data.size() > std::numeric_limits<uint32_t>::max() ||
                 meshlet_gpu_data.size() > std::numeric_limits<uint32_t>::max() ||
                 instance_gpu_data.size() > std::numeric_limits<uint32_t>::max(),
             "GPU scene data exceeds 32-bit shader indexing");
    const uint32_t vertex_base = static_cast<uint32_t>(packed_vertices.size());
    const uint32_t index_base = static_cast<uint32_t>(packed_indices.size());
    const uint32_t mesh_base = static_cast<uint32_t>(mesh_gpu_data.size());
    const uint32_t material_base = static_cast<uint32_t>(material_gpu_data.size());
    const uint32_t meshlet_base = static_cast<uint32_t>(meshlet_gpu_data.size());
    const uint32_t meshlet_vertices_base = static_cast<uint32_t>(meshlet_vertex_data.size());
    const uint32_t meshlet_triangles_base = static_cast<uint32_t>(meshlet_triangle_data.size());

    packed_vertices.insert(packed_vertices.end(), model.vertices.begin(), model.vertices.end());
    packed_indices.reserve(packed_indices.size() + model.indices.size());
    for (const uint32_t index : model.indices) {
      packed_indices.push_back(vertex_base + index);
    }
    for (const Material& material : model.materials) {
      material_gpu_data.emplace_back(MaterialGPUData{.albedo_idx = material.albedo_idx});
    }
    for (const MeshletGPUData& source_meshlet : model.meshlets) {
      MeshletGPUData meshlet = source_meshlet;
      meshlet.vertex_offset += meshlet_vertices_base;
      meshlet.triangle_offset += meshlet_triangles_base;
      meshlet_gpu_data.emplace_back(meshlet);
    }
    for (const uint32_t vertex_idx : model.meshlet_vertices) {
      meshlet_vertex_data.emplace_back(vertex_base + vertex_idx);
    }
    meshlet_triangle_data.insert(meshlet_triangle_data.end(), model.meshlet_triangles.begin(),
                                 model.meshlet_triangles.end());

    for (const Mesh& mesh : model.meshes) {
      FATAL_IF(mesh.material_idx >= model.materials.size(), "Mesh has an invalid material index");
      mesh_gpu_data.emplace_back(MeshGPUData{
          .material_id = material_base + mesh.material_idx,
          .meshlet_base = meshlet_base + mesh.meshlet_base,
          .meshlet_count = mesh.meshlet_count,
      });
    }

    for (const ModelDraw& draw : model.draws) {
      FATAL_IF(draw.mesh_idx >= model.meshes.size(), "Model draw has an invalid mesh index");
      const Mesh& mesh = model.meshes[draw.mesh_idx];
      FATAL_IF(instance_gpu_data.size() > std::numeric_limits<uint32_t>::max(),
               "GPU instance count exceeds 32-bit shader indexing");
      const uint32_t instance_id = static_cast<uint32_t>(instance_gpu_data.size());
      instance_gpu_data.emplace_back(InstanceGPUData{
          .transform = glm::transpose(draw.transform),
          .mesh_id = mesh_base + draw.mesh_idx,
      });
      draw_items_.emplace_back(DrawItem{
          .instance_data_idx = instance_id,
          .first_index = index_base + mesh.index_offset_idx,
          .index_count = mesh.index_count,
      });
      for (uint32_t meshlet_idx = 0; meshlet_idx < mesh.meshlet_count; ++meshlet_idx) {
        FATAL_IF(meshlet_candidates.size() == std::numeric_limits<uint32_t>::max(),
                 "GPU meshlet candidate count exceeds 32-bit shader indexing");
        meshlet_candidates.emplace_back(MeshletCandidate{
            .instance_id = instance_id,
            .meshlet_id = meshlet_base + mesh.meshlet_base + meshlet_idx,
        });
      }
    }
  }
  meshlet_candidate_count_ = static_cast<uint32_t>(meshlet_candidates.size());

  upload_gpu_buffer(*device_, upload_queue_, packed_vertices, vertices_buf_);
  upload_gpu_buffer(*device_, upload_queue_, packed_indices, indices_buf_);
  upload_gpu_buffer(*device_, upload_queue_, instance_gpu_data, instance_data_buf_);
  upload_gpu_buffer(*device_, upload_queue_, mesh_gpu_data, mesh_data_buf_);
  upload_gpu_buffer(*device_, upload_queue_, material_gpu_data, material_data_buf_);
  upload_gpu_buffer(*device_, upload_queue_, meshlet_gpu_data, meshlet_data_buf_);
  upload_gpu_buffer(*device_, upload_queue_, meshlet_vertex_data, meshlet_vertices_buf_);
  upload_gpu_buffer(*device_, upload_queue_, meshlet_triangle_data, meshlet_triangles_buf_);
  upload_gpu_buffer(*device_, upload_queue_, meshlet_candidates, meshlet_candidates_buf_);

  for (size_t i = 0; i < k_max_frames_in_flight; i++) {
    device_->create_buffer({.size = 1024ull * 1024 * 10, .memory_type = MemoryType::CpuVisible},
                           frame_scratch_buffers_[i]);
    frame_allocators_[i].emplace(gpu_cpu_range(frame_scratch_buffers_[i]));
  }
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

  {
    auto depth_att = RenderAttInfo::depth_stencil_att({.tex = &depth_att_tex_}, LoadOp::Clear,
                                                      {.depth_stencil = {.depth = 1.f}});
    RenderAttInfo color_atts[] = {
        RenderAttInfo::color_att({.tex = &color_att_tex_}, LoadOp::DontCare,
                                 {.color = glm::vec4{0.1, 0.2, 0.2, 1}}),
    };
    enc->begin_rendering(w, h, color_atts, &depth_att);
    enc->set_depth_stencil_state({
        .depth_test_enabled = true,
        .depth_write_enabled = true,
        .depth_compare = CompareOp::Less,
    });
    const glm::mat4 view_projection = projection_matrix * view_matrix;
    if (mesh_shaders_enabled_ && meshlet_candidate_count_ > 0) {
      enc->bind_pipeline(meshlet_pipeline_);
      auto root_data = frame_allocator->allocate<MeshletPassRoot>(1);
      *root_data.cpu = MeshletPassRoot{
          .view_proj = glm::transpose(view_projection),
          .frustum_planes = {},
          .vertices = reinterpret_cast<Vertex*>(vertices_buf_.gpu_ptr),
          .instances = reinterpret_cast<InstanceGPUData*>(instance_data_buf_.gpu_ptr),
          .meshes = reinterpret_cast<MeshGPUData*>(mesh_data_buf_.gpu_ptr),
          .materials = reinterpret_cast<MaterialGPUData*>(material_data_buf_.gpu_ptr),
          .meshlets = reinterpret_cast<MeshletGPUData*>(meshlet_data_buf_.gpu_ptr),
          .meshlet_vertices = reinterpret_cast<uint32_t*>(meshlet_vertices_buf_.gpu_ptr),
          .meshlet_triangles = reinterpret_cast<MeshletTriangle*>(meshlet_triangles_buf_.gpu_ptr),
          .candidates = reinterpret_cast<MeshletCandidate*>(meshlet_candidates_buf_.gpu_ptr),
          .candidate_count = meshlet_candidate_count_,
      };
      const auto frustum_planes = make_frustum_planes(view_projection);
      std::copy(frustum_planes.begin(), frustum_planes.end(), root_data.cpu->frustum_planes);
      const uint32_t task_groups =
          (meshlet_candidate_count_ + MESHLET_TASK_GROUP_SIZE - 1) / MESHLET_TASK_GROUP_SIZE;
      enc->draw_mesh_threadgroups(root_data.gpu, {task_groups, 1, 1},
                                  {MESHLET_TASK_GROUP_SIZE, 1, 1}, {MESHLET_TASK_GROUP_SIZE, 1, 1});
    } else {
      enc->bind_pipeline(basic_);
      for (const DrawItem& draw : draw_items_) {
        auto forward_root_data = frame_allocator->allocate<ForwardRoot>(1);
        *forward_root_data.cpu = ForwardRoot{
            .view_proj = glm::transpose(view_projection),
            .vertices = reinterpret_cast<Vertex*>(vertices_buf_.gpu_ptr),
            .instance_data = reinterpret_cast<InstanceGPUData*>(instance_data_buf_.gpu_ptr),
            .mesh_data = reinterpret_cast<MeshGPUData*>(mesh_data_buf_.gpu_ptr),
            .material_data = reinterpret_cast<MaterialGPUData*>(material_data_buf_.gpu_ptr),
            .instance_id = draw.instance_data_idx,
        };
        enc->draw_indexed(forward_root_data.gpu, draw.index_count, draw.first_index, indices_buf_);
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
      !load_shader(post_process_vs_, "post_process", ShaderType::Vertex) ||
      !load_shader(post_process_fs_, "post_process", ShaderType::Fragment)) {
    return;
  }

  device_->create_pipeline({.vertex_shader = &basic_vs_, .fragment_shader = &basic_fs_}, basic_);
  if (mesh_shaders_enabled_) {
    if (!load_shader(meshlet_task_shader_, "meshlet", ShaderType::Task) ||
        !load_shader(meshlet_shader_, "meshlet", ShaderType::Mesh) ||
        !load_shader(meshlet_fragment_shader_, "meshlet", ShaderType::Fragment)) {
      mesh_shaders_enabled_ = false;
      LERROR("mesh shader pipeline unavailable; using indexed draws");
    } else {
      device_->create_pipeline({.mesh_shader = &meshlet_shader_,
                                .task_shader = &meshlet_task_shader_,
                                .fragment_shader = &meshlet_fragment_shader_},
                               meshlet_pipeline_);
    }
  }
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
