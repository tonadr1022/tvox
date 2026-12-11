#pragma once

#include "graphics/BindlessTexture.hpp"
#include "graphics/ModelLoad.hpp"
#include "graphics/rhi/Graphics.hpp"
#include "graphics/shaders/ShaderCache.hpp"
#include "graphics/util/BumpAllocator.hpp"
#include "graphics/util/IndexAllocator.hpp"
#include "graphics/util/UploadQueue.hpp"

#include <SDL3/SDL_events.h>

#include <filesystem>
#include <memory>
#include <optional>
#include <string_view>

namespace gfx {
namespace rhi {
class Device;
}

struct DrawItem {
  uint32_t instance_data_idx;
  uint32_t first_index;
  uint32_t index_count;
};

class Renderer {
public:
  Renderer();
  ~Renderer();
  struct InitInfo {
    SDL_Window* window{};
    std::filesystem::path shader_root;
    std::filesystem::path cache_root;
    bool enable_mesh_shaders{};
  };

  struct CameraInfo {
    glm::vec3 position;
    glm::vec3 forward;
  };

  void init(const InitInfo& info);
  void render(const CameraInfo& camera);

  void process_debug_ui_event(const SDL_Event& event) {
  }

  bool debug_ui_wants_mouse() const {
    return false;
  }

  bool debug_ui_wants_keyboard() const {
    return false;
  }
  void shutdown_debug_ui() {
  }

private:
  void reload_shaders();
  void recreate_textures();
  /// Load a cooked metallib by logical technique id + stage (entry from registry).
  bool load_shader(rhi::Shader& shader, std::string_view technique, rhi::ShaderType stage);

  SDL_Window* window_{};
  std::optional<ShaderCache> shader_cache_;
  std::unique_ptr<gfx::rhi::Device> device_;
  gfx::rhi::Swapchain swapchain_;

  UploadQueue upload_queue_;
  rhi::TimelinePoint latest_completion_sema_;
  rhi::Shader basic_vs_;
  rhi::Shader basic_fs_;
  rhi::Shader meshlet_task_shader_;
  rhi::Shader meshlet_shader_;
  rhi::Shader meshlet_fragment_shader_;
  rhi::Shader post_process_vs_;
  rhi::Shader post_process_fs_;
  rhi::Pipeline basic_;
  rhi::Pipeline meshlet_pipeline_;
  rhi::Pipeline post_process_;
  bool mesh_shaders_enabled_{};
  size_t frame_num_{};
  size_t frames_in_flight_{2};

  BindlessTexture color_att_tex_;
  BindlessTexture depth_att_tex_;
  rhi::Buffer frame_scratch_buffers_[2];
  std::optional<BumpAllocator> frame_allocators_[2];
  rhi::CmdPool cmd_pools_[rhi::k_max_frames_in_flight];
  IndexAllocator texture_descriptor_index_allocator_;
  std::vector<Model> models_;
  std::vector<DrawItem> draw_items_;
  uint32_t meshlet_candidate_count_{};

  rhi::Buffer vertices_buf_;
  rhi::Buffer indices_buf_;
  rhi::Buffer instance_data_buf_;
  rhi::Buffer mesh_data_buf_;
  rhi::Buffer material_data_buf_;
  rhi::Buffer meshlet_data_buf_;
  rhi::Buffer meshlet_vertices_buf_;
  rhi::Buffer meshlet_triangles_buf_;
  rhi::Buffer meshlet_candidates_buf_;
};
} // namespace gfx
