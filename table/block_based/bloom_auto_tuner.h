//  Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).
//
// Auto-tuning for Bloom filter bits-per-key based on workload characteristics.
// This implements RFC-0002: Bloom Filter Auto-tuning

#pragma once

#include <atomic>
#include <cmath>
#include <limits>
#include <memory>

#include "rocksdb/env.h"
#include "rocksdb/table.h"
#include "util/mutexlock.h"

namespace ROCKSDB_NAMESPACE {

// Forward declarations
class Statistics;
class SystemClock;

// Workload profiler that tracks Bloom filter access patterns and performance.
// Thread-safe for concurrent updates.
class BloomWorkloadProfiler {
 public:
  struct Stats {
    // Total number of Get operations
    uint64_t total_gets = 0;

    // Number of Bloom filter checks performed
    uint64_t bloom_checks = 0;

    // Number of false positives (Bloom said yes, but key not found)
    uint64_t false_positives = 0;

    // Number of true negatives (Bloom said no, key confirmed not found)
    uint64_t true_negatives = 0;

    // Number of block reads avoided by Bloom filter
    uint64_t block_reads_avoided = 0;

    // Estimated number of keys in database
    uint64_t estimated_keys = 1000000;  // Default estimate

    // Estimated access rate (gets per second)
    double access_rate = 100.0;  // Default estimate

    // Miss rate (fraction of gets that don't find key)
    double miss_rate = 0.5;  // Default: 50% miss rate

    // Calculate hit rate (fraction of successful gets)
    double GetHitRate() const {
      if (total_gets == 0) return 0.5;  // Default 50%
      uint64_t hits = total_gets - true_negatives;
      return static_cast<double>(hits) / total_gets;
    }

    // Calculate false positive rate
    double GetFalsePositiveRate() const {
      if (bloom_checks == 0) return 0.01;  // Default 1%
      return static_cast<double>(false_positives) / bloom_checks;
    }

    // Update miss rate based on observed data
    void UpdateMissRate() {
      if (total_gets > 0) {
        miss_rate = static_cast<double>(true_negatives) / total_gets;
      }
    }
  };

  BloomWorkloadProfiler() = default;
  ~BloomWorkloadProfiler() = default;

  // Record a Get operation access
  void RecordAccess(bool found);

  // Record a Bloom filter check
  void RecordBloomCheck(bool bloom_match, bool key_found);

  // Record an avoided block read
  void RecordBlockReadAvoided();

  // Get current statistics (thread-safe snapshot)
  Stats GetStats() const;

  // Reset all statistics
  void Reset();

  // Update estimated key count
  void UpdateEstimatedKeys(uint64_t keys);

 private:
  mutable port::Mutex mutex_;
  Stats stats_;
};

// Cost model for calculating the total cost of a Bloom filter configuration.
// Balances memory cost against I/O cost.
class BloomCostModel {
 public:
  struct Config {
    double memory_cost_weight = 1.0;
    double io_cost_weight = 100.0;
  };

  explicit BloomCostModel(const Config& config = Config())
      : config_(config) {}

  // Calculate total cost for a given bits_per_key configuration
  double CalculateTotalCost(int bits_per_key,
                           const BloomWorkloadProfiler::Stats& stats) const;

  // Calculate expected false positive rate for bits_per_key
  // Using approximate formula: FP_rate ≈ 0.6185^(bits_per_key)
  static double CalculateFPRate(int bits_per_key);

  // Calculate memory cost component
  double CalculateMemoryCost(int bits_per_key,
                            const BloomWorkloadProfiler::Stats& stats) const;

  // Calculate I/O cost component
  double CalculateIOCost(int bits_per_key,
                        const BloomWorkloadProfiler::Stats& stats) const;

  // Update cost weights
  void UpdateConfig(const Config& config) { config_ = config; }

 private:
  Config config_;
};

// Optimizer that finds the optimal bits_per_key value.
class BloomOptimizer {
 public:
  explicit BloomOptimizer(const BloomCostModel::Config& cost_config = {})
      : cost_model_(cost_config) {}

  // Find optimal bits_per_key using brute-force search
  int FindOptimalBitsPerKey(const BloomWorkloadProfiler::Stats& stats,
                           int min_bits = 5,
                           int max_bits = 20);

  // Find optimal bits_per_key using gradient descent (faster for large ranges)
  int FindOptimalBitsPerKeyGradient(const BloomWorkloadProfiler::Stats& stats,
                                   int min_bits = 5,
                                   int max_bits = 20);

  // Update cost model configuration
  void UpdateCostConfig(const BloomCostModel::Config& config) {
    cost_model_.UpdateConfig(config);
  }

 private:
  BloomCostModel cost_model_;
};

// Adaptive runtime tuner that periodically adjusts Bloom filter configuration.
// Integrates with DBImpl to update table options for new SST files.
class AdaptiveBloomTuner {
 public:
  AdaptiveBloomTuner(const BloomFilterAutoTuningOptions& options,
                     SystemClock* clock,
                     Statistics* stats = nullptr);

  ~AdaptiveBloomTuner() = default;

  // Check if it's time to update and potentially update configuration.
  // Returns true if configuration was updated.
  bool MaybeUpdateConfiguration();

  // Record a Get operation (for profiling)
  void RecordGet(bool found) {
    profiler_.RecordAccess(found);
  }

  // Record a Bloom filter check
  void RecordBloomCheck(bool bloom_match, bool key_found) {
    profiler_.RecordBloomCheck(bloom_match, key_found);
  }

  // Record an avoided block read
  void RecordBlockReadAvoided() {
    profiler_.RecordBlockReadAvoided();
  }

  // Get current recommended bits_per_key
  int GetCurrentBitsPerKey() const {
    return current_bits_per_key_.load(std::memory_order_relaxed);
  }

  // Update estimated key count
  void UpdateEstimatedKeys(uint64_t keys) {
    profiler_.UpdateEstimatedKeys(keys);
  }

  // Get profiler statistics
  BloomWorkloadProfiler::Stats GetStats() const {
    return profiler_.GetStats();
  }

  // Force an immediate update check
  void ForceUpdate();

  // Reset profiler statistics
  void ResetStats() {
    profiler_.Reset();
  }

 private:
  BloomFilterAutoTuningOptions options_;
  SystemClock* clock_;
  Statistics* statistics_;

  BloomWorkloadProfiler profiler_;
  BloomOptimizer optimizer_;

  std::atomic<int> current_bits_per_key_;
  std::atomic<uint64_t> last_update_time_us_;
};

}  // namespace ROCKSDB_NAMESPACE
