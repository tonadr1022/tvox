#pragma once
#include "NoGraphicsAPI/types.h"
#include "StaticModel.hpp"
#include "TextureHeap.hpp"
#include "debug/ImGuiUI.hpp"
#include "scene/Scene.hpp"
#include <NoGraphicsAPIUtility/bump_allocator.hpp>
#include <SDL3/SDL_metal.h>
#include <array>
#include <expected>
#include <filesystem>
#include <glm/mat4x4.hpp>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

struct ImTextureData;

namespace gfx {
struct ImportedModel;

class Renderer {
public:
  struct InitInfo {
    SDL_Window* window{};
    gpu::Device* device{};
    std::filesystem::path shader_root;
  };

  explicit Renderer(const InitInfo& info);

  Renderer(const Renderer&) = delete;
  Renderer& operator=(const Renderer&) = delete;
  Renderer(Renderer&&) = delete;
  Renderer& operator=(Renderer&&) = delete;

  ~Renderer();

  struct CameraInfo {
    glm::vec3 position;
    glm::vec3 forward;
  };

  [[nodiscard]]
  std::expected<void, std::string> load_scene(std::span<const scene::Instance> instances);
  // returns true if frame rendered, false if no drawable available (e.g. minimized window)
  bool render_frame(const CameraInfo& camera);
  void on_imgui();
#ifdef TVOX_SOURCE_DIR
  void reload_graphics_pipelines(const std::filesystem::path& shader_root);
#endif

private:
  struct Frame {
    gpu::CommandPool* pool{};
    gpu::GpuHeap scratch{};
    gpu::TimelinePoint completion{};

    uint64 timestamps[2]{};
  };

  struct ResidentModel {
    ResidentModel() = default;
    ResidentModel(const ResidentModel&) = delete;
    ResidentModel& operator=(const ResidentModel&) = delete;
    ~ResidentModel();

    gpu::GpuHeap geometry{};
    gpu::GpuRange indices{};
    size_t mesh_instance_count{};
    std::vector<Texture> images;
    StaticModel data{};
  };

  void upload_static_model(gpu::UploadQueue& uploads, ResidentModel& resident,
                           const ImportedModel& model, std::span<const glm::vec3> positions);
  void draw_static_models(gpu::CommandBuffer* commands, gpu::BumpAllocator& scratch,
                          const glm::mat4& view_projection) const;
  std::expected<void, std::string> update_imgui_textures();
  std::expected<void, std::string> resize_render_target_textures(gpu::CommandBuffer* commands,
                                                                 gpu::uint32x2 extent);
  void present(gpu::CommandBuffer* commands, Frame& frame);

  gpu::Device* device_{};
  std::array<Frame, 2> frames_{};
  size_t frame_index_{};
  gpu::TimelinePoint latest_timeline_pt_{};
  TextureStore textures_;
  gpu::DeleteQueue delete_queue_;
  std::vector<std::unique_ptr<ResidentModel>> resident_models_;
  std::unordered_map<ImTextureData*, Texture> imgui_textures_;
  Texture scene_color_;
  Texture scene_depth_;
  gpu::SamplerDescriptorHeap* samplers_{};
  gpu::uint32x2 extent_{};
  gpu::RenderView* color_{};
  gpu::RenderView* depth_{};

  struct Stats {
    double last_frame_time_ms;
  } stats_;

  enum class Pipeline : size_t { Forward, PostProcess, ImGui, Count };
  struct DestroyPipeline {
    void operator()(gpu::PSO* pipeline) const;
  };
  using Pipelines =
      std::array<std::unique_ptr<gpu::PSO, DestroyPipeline>, static_cast<size_t>(Pipeline::Count)>;

  Pipelines create_graphics_pipelines(const std::filesystem::path& shader_root);
  Pipelines pipelines_{};
#ifdef TVOX_SOURCE_DIR
  std::filesystem::path shader_root_;
#endif

  gpu::PSO* get_pipeline(Pipeline id) const {
    return pipelines_[static_cast<size_t>(id)].get();
  }
};
} // namespace gfx
