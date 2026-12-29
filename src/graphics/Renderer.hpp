#pragma once
// TODO: remove this include. clean up all these includes
#include "ModelLoad.hpp"
#include "NoGraphicsAPI/NoGraphicsAPI.hpp"
#include "TextureHeap.hpp"
#include "cull_meshlets_shared.h"
#include "graphics/BufferAllocator.hpp"
#include "graphics/Timestamps.hpp"
#include "meshlet_draw_shared.h"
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

class Renderer {
public:
  struct Options {
    bool occlusion_culling = true;
    bool benchmark = false;
    std::optional<gpu::uint32x2> headless_extent;
  };

  explicit Renderer(gpu::Device* device, Options options);

  Renderer(const Renderer&) = delete;
  Renderer& operator=(const Renderer&) = delete;
  Renderer(Renderer&&) = delete;
  Renderer& operator=(Renderer&&) = delete;

  ~Renderer();

  struct CameraInfo {
    float3 position;
    float3 forward;
  };

  ref_ptr<Model> upload_model(const ::gfx::ModelUploadData& model);
  [[nodiscard]]
  RenderInstanceHandle add_model_instance(const ref_ptr<Model>& model,
                                          const Transform& model_transform);

  // returns true if frame rendered, false if no drawable available (e.g. minimized window)
  bool render_frame(const CameraInfo& camera);
  void on_imgui() const;

  enum class SceneAttachment { Color, Depth };

  struct SceneReadback {
    gpu::uint32x2 extent;
    uint32 channels;
    std::vector<float> pixels;
  };

  // Synchronously capture the last rendered scene attachment before post-processing and UI.
  std::expected<SceneReadback, std::string> readback_scene(SceneAttachment attachment) const;

private:
  using MaterialHandle = gpu::HeapAllocation<MaterialGPUData>;

  struct Frame {
    gpu::CommandPool* pool{};
    gpu::GpuHeap scratch{};
    gpu::GpuHeap meshlet_counts_readback{};
    bool has_meshlet_counts{};
    gpu::TimelinePoint completion{};

    TimestampManager timestamps;
  };

  struct ModelGPUResources {
    ModelGPUResources() = default;
    ModelGPUResources(const ModelGPUResources&) = delete;
    ModelGPUResources& operator=(const ModelGPUResources&) = delete;

    uint32 mesh_instance_count{};
    std::vector<Texture> images;

    Allocation<Vertex> vertices;
    Allocation<uint32> indices;
    Allocation<MeshGPUData> meshes;
    Allocation<uint32> meshlet_vertices;
    Allocation<MeshletTriangle> meshlet_triangles;
    Allocation<MeshletGPUData> meshlets;

    std::vector<MeshGPUData> meshes_cpu;

    MaterialHandle material_alloc;
    uint32 meshlet_draw_count;
    uint32 meshlet_range_max_count;
  };

  void render_opaque_meshlets(gpu::CommandBuffer* commands, gpu::BumpAllocator& scratch,
                              Frame& frame, const float3& camera_position, const float4x4& view,
                              const float4x4& projection);
  void draw_visible_meshlet_batches(gpu::CommandBuffer* commands, gpu::BumpAllocator& scratch,
                                    const float4x4& view_projection,
                                    const MeshletInstanceRef* visible_meshlets,
                                    const VisibleMeshletCounts* counts,
                                    gpu::GpuCpuRange<MeshDrawIndirectArgs> draw_args,
                                    uint32 batch_count) const;
  void update_imgui_textures();
  std::expected<void, std::string> resize_render_target_textures(gpu::CommandBuffer* commands,
                                                                 gpu::uint32x2 extent);
  void present(gpu::CommandBuffer* commands, Frame& frame);
  void collect_completed_frame_stats(Frame& frame);
  void build_hiz_pyramid(gpu::CommandBuffer* commands, gpu::BumpAllocator& scratch);
  HiZOcclusionParams make_hiz_occlusion_params(const float4x4& view,
                                               const float4x4& projection) const;

  enum class Pipeline : size_t {
    DrawVisibleMeshlets,
    BuildHiZPyramid,
    BuildInstanceMeshletRanges,
    ResetMeshletRangeCount,
    CullPrimaryMeshlets,
    RetestDeferredMeshlets,
    PrepareMeshletCulling,
    BuildPrimaryCullArgs,
    BuildRetestDrawArgs,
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
  void rebuild_and_upload_instance_datas_if_dirty();
  void rebuild_mesh_gpu_datas_if_dirty();

  gpu::Device* device_{};
  Options options_;
  Pipelines pipelines_{};
  static constexpr size_t frames_in_flight = 2;
  std::array<Frame, frames_in_flight> frames_{};
  size_t frame_index_{};
  gpu::TimelinePoint latest_timeline_pt_{};
  gpu::DeleteQueue delete_queue_;
  TextureDescriptorStore texture_descriptors_;
  TextureStore textures_;

  // TODO: just merge all these into 1? it's all the same lowkey. just need alignment
  BufferAllocator vertex_allocator_{device_};
  BufferAllocator index_allocator_{device_};
  BufferAllocator mesh_data_allocator_{device_};
  BufferAllocator meshlet_triangle_allocator_{device_};
  BufferAllocator meshlet_vertex_allocator_{device_};
  BufferAllocator meshlet_data_allocator_{device_};
  BufferAllocator instance_data_allocator_{device_};

  struct Geometry {
    uint32 total_meshlet_ranges{};
    uint32 total_meshlet_draws{};
    uint32 total_meshes{};
  } geo_{};

  gpu::GpuHeap instance_gpu_data_heap_{};
  std::vector<InstanceGPUData> instance_datas_;
  bool instance_datas_dirty_{};

  gpu::GpuHeap mesh_gpu_data_heap_{};
  std::vector<MeshGPUData> mesh_gpu_datas_;
  bool mesh_datas_dirty_{};

  std::vector<std::unique_ptr<ModelGPUResources>> resident_models_;

  struct StaticRenderEntity {
    // TODO: instance transform allocation handle
    std::vector<InstanceGPUData> instance_datas;
  };

  std::vector<StaticRenderEntity> static_render_entities_;

  std::unordered_map<ImTextureData*, Texture> imgui_textures_;
  Texture color_;
  Texture depth_;
  Texture display_;
  gpu::SamplerDescriptorHeap* sampler_heap_{};
  gpu::uint32x2 extent_{};
  gpu::RenderView* color_view_{};
  gpu::RenderView* depth_view_{};
  gpu::RenderView* display_view_{};
  HiZOcclusionParams previous_frame_hiz_{};

  struct DepthPyramid {
    struct Mip {
      TextureDescriptor source;
      TextureDescriptor destination;
    };

    Texture texture;
    gpu::uint32x2 extent{};
    std::vector<Mip> mips;
  };
  std::unique_ptr<DepthPyramid> depth_pyramid_;

  struct MaterialMgr {
    using MaterialT = MaterialGPUData;
    explicit MaterialMgr(gpu::Device* device)
        : material_heap_(gpu::create_gpu_heap(device, k_max_materials * sizeof(MaterialT),
                                              gpu::MemoryType::gpu_only)),
          material_allocator_(material_heap_.range, k_max_materials) {
    }

    ~MaterialMgr() {
      gpu::destroy_gpu_heap(material_heap_);
    }

    MaterialHandle allocate(std::span<const MaterialT> materials) {
      auto allocation = material_allocator_.allocate<MaterialT>(materials.size());
      FATAL_IF(!allocation.range.gpu, "Material allocation failed");
      return allocation;
    }

    uint32 get_base_idx(MaterialHandle handle) const {
      FATAL_IF(!handle.range.gpu, "Invalid material allocation handle");
      return static_cast<uint32>(reinterpret_cast<uintptr_t>(handle.range.gpu) -
                                 reinterpret_cast<uintptr_t>(material_heap_.range.gpu)) /
             sizeof(MaterialT);
    }

    void free(MaterialHandle& allocation) {
      FATAL_IF(!allocation.range.gpu, "Attempting to free unallocated material allocation");
      material_allocator_.free(allocation);
      allocation = {};
    }

    gpu::GpuHeap material_heap_{};
    gpu::HeapAllocator material_allocator_;
    static constexpr uint32 k_max_materials = 1024;
  } material_mgr_;

  BufferAllocator buffer_allocators_[frames_in_flight] = {BufferAllocator{device_},
                                                          BufferAllocator{device_}};

  TimestampStatCache timestamp_stats_;
  struct Stats {
    uint32 primary_triangles{};
    uint32 retest_triangles{};
  } stats_;

  gpu::PSO* get_pipeline(Pipeline id) const {
    return pipelines_[static_cast<size_t>(id)].get();
  }
};

} // namespace gfx
