//  Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).

#pragma once

#include <algorithm>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace ROCKSDB_NAMESPACE {

// Statistics for a single mutex/lock
struct LockStats {
  std::string mutex_name;
  uint64_t lock_count = 0;
  uint64_t contention_count = 0;  // Times waited
  uint64_t total_wait_time_us = 0;
  uint64_t total_hold_time_us = 0;
  uint64_t max_wait_time_us = 0;

  LockStats() = default;
  LockStats(const std::string& name) : mutex_name(name) {}

  double GetContentionRate() const {
    return lock_count > 0 ? static_cast<double>(contention_count) / lock_count
                          : 0.0;
  }

  uint64_t GetAvgWaitTimeUs() const {
    return contention_count > 0 ? total_wait_time_us / contention_count : 0;
  }

  uint64_t GetAvgHoldTimeUs() const {
    return lock_count > 0 ? total_hold_time_us / lock_count : 0;
  }
};

// Lock contention profiler for tracking mutex performance
// Thread-safe for concurrent updates from multiple mutexes
class LockProfiler {
 public:
  LockProfiler();
  ~LockProfiler();

  // Record a lock attempt
  void RecordLockAttempt(const std::string& mutex_name);

  // Record wait time when contention occurred
  void RecordWait(const std::string& mutex_name, uint64_t wait_time_us);

  // Record hold time
  void RecordHold(const std::string& mutex_name, uint64_t hold_time_us);

  // Get top-K mutexes by total wait time
  std::vector<LockStats> GetTopContentionMutexes(size_t top_k = 10) const;

  // Reset all statistics
  void Reset();

  // Enable/disable profiling (can be toggled at runtime)
  void SetEnabled(bool enabled) { enabled_.store(enabled); }
  bool IsEnabled() const { return enabled_.load(); }

  // Set sampling rate (1 = all locks, 100 = 1% sampling)
  void SetSamplingRate(int rate) { sampling_rate_.store(rate); }
  int GetSamplingRate() const { return sampling_rate_.load(); }

  // Check if this lock attempt should be sampled
  bool ShouldSample() const;

 private:
  struct MutexStats {
    std::atomic<uint64_t> lock_count{0};
    std::atomic<uint64_t> contention_count{0};
    std::atomic<uint64_t> total_wait_time_us{0};
    std::atomic<uint64_t> total_hold_time_us{0};
    std::atomic<uint64_t> max_wait_time_us{0};
  };

  mutable std::mutex mutex_;
  std::unordered_map<std::string, std::unique_ptr<MutexStats>> stats_;
  std::atomic<bool> enabled_{true};
  std::atomic<int> sampling_rate_{1};  // 1 = 100% sampling
  mutable std::atomic<uint64_t> sample_counter_{0};

  // Get or create stats for a mutex
  MutexStats* GetOrCreateStats(const std::string& mutex_name);
};

}  // namespace ROCKSDB_NAMESPACE
