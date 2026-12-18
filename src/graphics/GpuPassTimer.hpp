#pragma once

#include <algorithm>
#include <array>
#include <cstddef>

template <size_t N = 64>
class GpuPassTimer {
  static_assert(N > 0, "Window size N must be greater than 0");

public:
  // Call when the GPU query for this pass resolves (e.g., 2-3 frames later)
  void push_ms(double duration_ms) {
    if (count_ == N) {
      sum_ -= samples_[index_];
    } else {
      ++count_;
    }

    samples_[index_] = duration_ms;
    sum_ += duration_ms;
    index_ = (index_ + 1) % N;
  }

  double avg_ms() const {
    return count_ > 0 ? sum_ / static_cast<double>(count_) : 0.0;
  }

  double min_ms() const {
    if (count_ == 0) {
      return 0.0;
    }
    return *std::min_element(samples_.begin(), samples_.begin() + count_);
  }

  double max_ms() const {
    if (count_ == 0) {
      return 0.0;
    }
    return *std::max_element(samples_.begin(), samples_.begin() + count_);
  }

  double last_ms() const {
    if (count_ == 0) {
      return 0.0;
    }
    size_t last_idx = (index_ == 0) ? (N - 1) : (index_ - 1);
    return samples_[last_idx];
  }

  void reset() {
    samples_.fill(0.0);
    sum_ = 0.0;
    index_ = 0;
    count_ = 0;
  }

private:
  std::array<double, N> samples_{};
  double sum_ = 0.0;
  size_t index_ = 0;
  size_t count_ = 0;
};
