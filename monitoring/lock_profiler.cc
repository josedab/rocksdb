//  Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).

#include "monitoring/lock_profiler.h"

#include <algorithm>

namespace ROCKSDB_NAMESPACE {

LockProfiler::LockProfiler() = default;

LockProfiler::~LockProfiler() = default;

void LockProfiler::RecordLockAttempt(const std::string& mutex_name) {
  if (!enabled_.load(std::memory_order_relaxed)) {
    return;
  }

  if (!ShouldSample()) {
    return;
  }

  MutexStats* stats = GetOrCreateStats(mutex_name);
  if (stats) {
    stats->lock_count.fetch_add(1, std::memory_order_relaxed);
  }
}

void LockProfiler::RecordWait(const std::string& mutex_name,
                              uint64_t wait_time_us) {
  if (!enabled_.load(std::memory_order_relaxed)) {
    return;
  }

  MutexStats* stats = GetOrCreateStats(mutex_name);
  if (stats) {
    stats->contention_count.fetch_add(1, std::memory_order_relaxed);
    stats->total_wait_time_us.fetch_add(wait_time_us,
                                        std::memory_order_relaxed);

    // Update max wait time (best effort, may not be perfectly accurate under
    // high concurrency)
    uint64_t current_max = stats->max_wait_time_us.load(std::memory_order_relaxed);
    while (wait_time_us > current_max) {
      if (stats->max_wait_time_us.compare_exchange_weak(
              current_max, wait_time_us, std::memory_order_relaxed)) {
        break;
      }
    }
  }
}

void LockProfiler::RecordHold(const std::string& mutex_name,
                              uint64_t hold_time_us) {
  if (!enabled_.load(std::memory_order_relaxed)) {
    return;
  }

  MutexStats* stats = GetOrCreateStats(mutex_name);
  if (stats) {
    stats->total_hold_time_us.fetch_add(hold_time_us,
                                        std::memory_order_relaxed);
  }
}

std::vector<LockStats> LockProfiler::GetTopContentionMutexes(
    size_t top_k) const {
  std::vector<LockStats> all_stats;

  {
    std::lock_guard<std::mutex> lock(mutex_);
    all_stats.reserve(stats_.size());

    for (const auto& [name, stats] : stats_) {
      LockStats ls(name);
      ls.lock_count = stats->lock_count.load(std::memory_order_relaxed);
      ls.contention_count =
          stats->contention_count.load(std::memory_order_relaxed);
      ls.total_wait_time_us =
          stats->total_wait_time_us.load(std::memory_order_relaxed);
      ls.total_hold_time_us =
          stats->total_hold_time_us.load(std::memory_order_relaxed);
      ls.max_wait_time_us =
          stats->max_wait_time_us.load(std::memory_order_relaxed);
      all_stats.push_back(ls);
    }
  }

  // Sort by total wait time (descending)
  std::sort(all_stats.begin(), all_stats.end(),
            [](const LockStats& a, const LockStats& b) {
              return a.total_wait_time_us > b.total_wait_time_us;
            });

  // Return top-K
  if (all_stats.size() > top_k) {
    all_stats.resize(top_k);
  }

  return all_stats;
}

void LockProfiler::Reset() {
  std::lock_guard<std::mutex> lock(mutex_);
  stats_.clear();
  sample_counter_.store(0, std::memory_order_relaxed);
}

bool LockProfiler::ShouldSample() const {
  int rate = sampling_rate_.load(std::memory_order_relaxed);
  if (rate <= 1) {
    return true;  // Always sample
  }

  // Simple counter-based sampling
  uint64_t counter = sample_counter_.fetch_add(1, std::memory_order_relaxed);
  return (counter % rate) == 0;
}

LockProfiler::MutexStats* LockProfiler::GetOrCreateStats(
    const std::string& mutex_name) {
  // Fast path: stats already exists (lock-free read)
  {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = stats_.find(mutex_name);
    if (it != stats_.end()) {
      return it->second.get();
    }
  }

  // Slow path: create new stats entry
  {
    std::lock_guard<std::mutex> lock(mutex_);
    // Double-check in case another thread created it
    auto it = stats_.find(mutex_name);
    if (it != stats_.end()) {
      return it->second.get();
    }

    auto new_stats = std::make_unique<MutexStats>();
    auto* ptr = new_stats.get();
    stats_[mutex_name] = std::move(new_stats);
    return ptr;
  }
}

}  // namespace ROCKSDB_NAMESPACE
