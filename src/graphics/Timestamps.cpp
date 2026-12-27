#include "Timestamps.hpp"
#include "core/Assert.hpp"

namespace gfx {

TimestampManager::TimestampManager() {
  timestamps_.resize(k_max_timestamps);
}
void TimestampManager::write_timestamp_begin(gpu::CommandBuffer* commands,
                                             const std::string& name) {
  gpu::write_timestamp(commands, &timestamps_[curr_timestamp_idx_]);

  auto it = pairs_.emplace(name, Pair{curr_timestamp_idx_, 0});
  FATAL_IF(!it.second, "Duplicate timestamp name {}", name);

  curr_timestamp_idx_++;
  FATAL_IF(curr_timestamp_idx_ >= k_max_timestamps, "Too many timestamps");
}
void TimestampManager::write_timestamp_end(gpu::CommandBuffer* commands, const std::string& name) {
  gpu::write_timestamp(commands, &timestamps_[curr_timestamp_idx_]);

  auto it = pairs_.find(name);
  FATAL_IF(it == pairs_.end(), "No matching begin timestamp for {}", name);
  it->second.end_idx = curr_timestamp_idx_;

  curr_timestamp_idx_++;
  FATAL_IF(curr_timestamp_idx_ >= k_max_timestamps, "Too many timestamps");
}

std::span<TimestampManager::ReadResult> TimestampManager::read_and_clear(gpu::Device* device,
                                                                         gpu::CommandPool* pool) {
  gpu::read_timestamps(pool);

  result_cache_.clear();
  result_cache_.reserve(pairs_.size());
  for (const auto& [name, pair] : pairs_) {
    const uint64 begin = timestamps_[pair.begin_idx];
    const uint64 end = timestamps_[pair.end_idx];

    constexpr double ns_per_us = 1'000.0;
    const double duration_us = static_cast<double>(end - begin) *
                               gpu::get_device_caps(device).timestamp_period_ns / ns_per_us;
    result_cache_.push_back({duration_us, begin, end, name});
  }

  curr_timestamp_idx_ = 0;
  pairs_.clear();
  timestamps_.assign(k_max_timestamps, 0);

  return result_cache_;
}

ScopedTimestampRecorder::ScopedTimestampRecorder(TimestampManager& manager,
                                                 gpu::CommandBuffer* commands, std::string name,
                                                 TimestampManager::Scope scope)
    : manager_(manager), commands_(commands), name_(std::move(name)),
      enabled_(manager.is_enabled(scope)) {
  if (enabled_) {
    manager_.write_timestamp_begin(commands_, name_);
  }
}
ScopedTimestampRecorder::~ScopedTimestampRecorder() {
  if (enabled_) {
    manager_.write_timestamp_end(commands_, name_);
  }
}
} // namespace gfx
