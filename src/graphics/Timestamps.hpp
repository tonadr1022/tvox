#pragma once

#include "graphics/GpuPassTimer.hpp"
#include <NoGraphicsAPI/NoGraphicsAPI.hpp>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace gfx {

class TimestampManager {
public:
  enum class Scope { Frame, Pass };

  TimestampManager();

  void set_pass_timing_enabled(bool enabled) {
    pass_timing_enabled_ = enabled;
  }
  bool is_enabled(Scope scope) const {
    return scope == Scope::Frame || pass_timing_enabled_;
  }

  void write_timestamp_begin(gpu::CommandBuffer* commands, const std::string& name);

  void write_timestamp_end(gpu::CommandBuffer* commands, const std::string& name);

  struct ReadResult {
    double duration_us;
    uint64 begin;
    uint64 end;
    std::string name;
  };

  std::span<ReadResult> read_and_clear(gpu::Device* device, gpu::CommandPool* pool);

private:
  bool pass_timing_enabled_{true};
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

struct TimestampStatCache {
  std::unordered_map<std::string, GpuPassTimer<>> timers;
};

class ScopedTimestampRecorder {
public:
  ScopedTimestampRecorder(TimestampManager& manager, gpu::CommandBuffer* commands, std::string name,
                          TimestampManager::Scope scope = TimestampManager::Scope::Pass);

  ~ScopedTimestampRecorder();

private:
  TimestampManager& manager_;
  gpu::CommandBuffer* commands_;
  std::string name_;
  bool enabled_;
};

#define TVOX_CONCAT_IMPL(a, b) a##b
#define TVOX_CONCAT(a, b) TVOX_CONCAT_IMPL(a, b)

#define SCOPED_GPU_TIMESTAMP(timestamps, commands, name)                                           \
  ScopedTimestampRecorder TVOX_CONCAT(gpu_timestamp_recorder_, __LINE__) {                         \
    timestamps, commands, name                                                                     \
  }

} // namespace gfx
