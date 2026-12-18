#pragma once
#include "StaticModel.hpp"
#include "TextureHeap.hpp"
#include "core/Assert.hpp"
#include "scene/Scene.hpp"
#include <NoGraphicsAPIUtility/bump_allocator.hpp>
#include <array>
#include <expected>
#include <glm/mat4x4.hpp>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

struct ImTextureData;

namespace gfx {
struct ImportedModel;

class TimestampManager {
public:
  TimestampManager() {
    timestamps_.resize(k_max_timestamps);
  }

  void reset() {
  }

  void write_timestamp_begin(gpu::CommandBuffer* commands, const std::string& name) {
    gpu::write_timestamp(commands, &timestamps_[curr_timestamp_idx_]);

    auto it = pairs_.emplace(name, Pair{curr_timestamp_idx_, 0});
    FATAL_IF(!it.second, "Duplicate timestamp name {}", name);

    curr_timestamp_idx_++;
    FATAL_IF(curr_timestamp_idx_ >= k_max_timestamps, "Too many timestamps");
  }

  void write_timestamp_end(gpu::CommandBuffer* commands, const std::string& name) {
    gpu::write_timestamp(commands, &timestamps_[curr_timestamp_idx_]);

    auto it = pairs_.find(name);
    FATAL_IF(it == pairs_.end(), "No matching begin timestamp for {}", name);
    it->second.end_idx = curr_timestamp_idx_;

    curr_timestamp_idx_++;
    FATAL_IF(curr_timestamp_idx_ >= k_max_timestamps, "Too many timestamps");
  }

  struct ReadResult {
    double duration_ms;
    uint64 begin;
    uint64 end;
    std::string name;
  };

  std::span<ReadResult> read_and_clear(gpu::Device* device, gpu::CommandPool* pool) {
    gpu::read_timestamps(pool);

    result_cache_.clear();
    result_cache_.reserve(pairs_.size());
    for (const auto& [name, pair] : pairs_) {
      const uint64 begin = timestamps_[pair.begin_idx];
      const uint64 end = timestamps_[pair.end_idx];

      constexpr double ns_per_ms = 1'000'000.0;
      const double duration_ms = static_cast<double>(end - begin) *
                                 gpu::get_device_caps(device).timestamp_period_ns / ns_per_ms;
      result_cache_.push_back({duration_ms, begin, end, name});
    }

    curr_timestamp_idx_ = 0;
    pairs_.clear();
    timestamps_.assign(k_max_timestamps, 0);

    return result_cache_;
  }

private:
  std::vector<uint64_t> timestamps_;
  size_t curr_timestamp_idx_{};

  struct Pair {
    uint64_t begin_idx;
    uint64_t end_idx;
  };

  std::unordered_map<std::string, Pair> pairs_;
  std::vector<ReadResult> result_cache_;

  static constexpr size_t k_max_timestamps = 1024;
  static constexpr size_t k_max_pairs = k_max_timestamps / 2;
};

class ScopedTimestampRecorder {
public:
  ScopedTimestampRecorder(TimestampManager& manager, gpu::CommandBuffer* commands, std::string name)
      : manager_(manager), commands_(commands), name_(std::move(name)) {
    manager_.write_timestamp_begin(commands_, name_);
  }

  ~ScopedTimestampRecorder() {
    manager_.write_timestamp_end(commands_, name_);
  }

private:
  TimestampManager& manager_;
  gpu::CommandBuffer* commands_;
  std::string name_;
};

class Renderer {
public:
  explicit Renderer(gpu::Device* device);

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

private:
  struct Frame {
    gpu::CommandPool* pool{};
    gpu::GpuHeap scratch{};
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

  enum class Pipeline : size_t { Forward, PostProcess, ImGui, Count };
  struct DestroyPipeline {
    void operator()(gpu::PSO* pipeline) const;
  };
  using Pipelines =
      std::array<std::unique_ptr<gpu::PSO, DestroyPipeline>, static_cast<size_t>(Pipeline::Count)>;

  Pipelines create_graphics_pipelines();

  gpu::Device* device_{};
  Pipelines pipelines_{};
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

  gpu::PSO* get_pipeline(Pipeline id) const {
    return pipelines_[static_cast<size_t>(id)].get();
  }
};
} // namespace gfx
