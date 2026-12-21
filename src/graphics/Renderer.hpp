#pragma once
#include "GeometryManager.hpp"
#include "NoGraphicsAPI/NoGraphicsAPI.hpp"
#include "NoGraphicsAPIUtility/heap_allocator.hpp"
#include "TextureHeap.hpp"
#include "graphics/Timestamps.hpp"
#include "meshlet2_shared.h"
#include "meshlet_cull_shared.h"
#include "scene/Scene.hpp"
#include <NoGraphicsAPIUtility/bump_allocator.hpp>
#include <array>
#include <expected>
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
  explicit Renderer(gpu::Device* device);

  Renderer(const Renderer&) = delete;
  Renderer& operator=(const Renderer&) = delete;
  Renderer(Renderer&&) = delete;
  Renderer& operator=(Renderer&&) = delete;

  ~Renderer();

  struct CameraInfo {
    float3 position;
    float3 forward;
  };

  [[nodiscard]]
  std::expected<void, std::string> load_scene(std::span<const scene::Instance> instances);
  // returns true if frame rendered, false if no drawable available (e.g. minimized window)
  bool render_frame(const CameraInfo& camera);
  void on_imgui() const;

private:
  struct Frame {
    gpu::CommandPool* pool{};
    gpu::GpuHeap scratch{};
    gpu::GpuHeap gpu_only_scratch{};
    gpu::TimelinePoint completion{};

    TimestampManager timestamps;
    // uint64 timestamps[2]{};
  };

  struct ResidentModel {
    ResidentModel() = default;
    ResidentModel(const ResidentModel&) = delete;
    ResidentModel& operator=(const ResidentModel&) = delete;
    ~ResidentModel();

    gpu::GpuHeap geometry{};
    size_t mesh_instance_count{};
    std::vector<Texture> images;
    // StaticModel data{};
    // Allocation<MaterialGPUData> materials;
    ModelGeometryAllocation geometry_alloc;
  };

  void upload_static_model(gpu::UploadQueue& uploads, ResidentModel& resident,
                           const ImportedModel& model);
  void draw_static_models(gpu::CommandBuffer* commands, gpu::BumpAllocator& scratch,
                          const float4x4& view_projection) const;
  void draw_static_models2(gpu::CommandBuffer* commands, gpu::BumpAllocator& scratch,
                           const float4x4& view_projection,
                           gpu::GpuCpuRange<MeshDispatchParams> draw_buf) const;
  std::expected<void, std::string> update_imgui_textures();
  std::expected<void, std::string> resize_render_target_textures(gpu::CommandBuffer* commands,
                                                                 gpu::uint32x2 extent);
  void present(gpu::CommandBuffer* commands, Frame& frame);

  enum class Pipeline : size_t {
    Forward,
    Forward2,
    MeshletCull,
    MeshletCullPrep,
    PostProcess,
    ImGui,
    Count
  };
  struct DestroyPipeline {
    void operator()(gpu::PSO* pipeline) const;
  };
  using Pipelines =
      std::array<std::unique_ptr<gpu::PSO, DestroyPipeline>, static_cast<size_t>(Pipeline::Count)>;

  Pipelines create_graphics_pipelines();

  gpu::Device* device_{};
  Pipelines pipelines_{};
  static constexpr size_t frames_in_flight = 2;
  std::array<Frame, frames_in_flight> frames_{};
  size_t frame_index_{};
  gpu::TimelinePoint latest_timeline_pt_{};
  TextureStore textures_;
  gpu::DeleteQueue delete_queue_;
  GeometryManager geometry_manager_;
  std::vector<std::unique_ptr<ResidentModel>> resident_models_;
  struct AllData2 {
    gpu::GpuCpuRange<MeshletRange> meshlet_ranges;
    std::array<gpu::GpuCpuRange<MeshletWorkItem>, frames_in_flight> scratch_meshlet_work_items;
    uint32 meshlet_work_item_cnt{};
    uint32 meshlet_range_cnt{};
  } data_;
  std::unordered_map<ImTextureData*, Texture> imgui_textures_;
  Texture scene_color_;
  Texture scene_depth_;
  gpu::SamplerDescriptorHeap* samplers_{};
  gpu::uint32x2 extent_{};
  gpu::RenderView* color_{};
  gpu::RenderView* depth_{};

  // TODO: resizeable single heap
  MultiHeapAllocator material_buffer_{device_};

  TimestampStatCache timestamp_stats_;
  struct Stats {
  } stats_;

  gpu::PSO* get_pipeline(Pipeline id) const {
    return pipelines_[static_cast<size_t>(id)].get();
  }
};
} // namespace gfx
