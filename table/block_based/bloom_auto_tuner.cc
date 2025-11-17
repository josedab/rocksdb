//  Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).

#include "table/block_based/bloom_auto_tuner.h"

#include <algorithm>
#include <cmath>

#include "monitoring/statistics.h"
#include "port/port.h"
#include "rocksdb/system_clock.h"

namespace ROCKSDB_NAMESPACE {

// ============================================================================
// BloomWorkloadProfiler Implementation
// ============================================================================

void BloomWorkloadProfiler::RecordAccess(bool found) {
  MutexLock lock(&mutex_);
  stats_.total_gets++;
  if (!found) {
    stats_.true_negatives++;
  }
}

void BloomWorkloadProfiler::RecordBloomCheck(bool bloom_match,
                                            bool key_found) {
  MutexLock lock(&mutex_);
  stats_.bloom_checks++;

  if (bloom_match && !key_found) {
    // False positive: Bloom said yes but key not found
    stats_.false_positives++;
  } else if (!bloom_match) {
    // True negative: Bloom correctly identified non-existent key
    stats_.block_reads_avoided++;
  }
}

void BloomWorkloadProfiler::RecordBlockReadAvoided() {
  MutexLock lock(&mutex_);
  stats_.block_reads_avoided++;
}

BloomWorkloadProfiler::Stats BloomWorkloadProfiler::GetStats() const {
  MutexLock lock(&mutex_);
  Stats snapshot = stats_;
  // Update derived metrics
  const_cast<BloomWorkloadProfiler::Stats&>(snapshot).UpdateMissRate();
  return snapshot;
}

void BloomWorkloadProfiler::Reset() {
  MutexLock lock(&mutex_);
  uint64_t estimated_keys = stats_.estimated_keys;
  double access_rate = stats_.access_rate;
  stats_ = Stats();
  stats_.estimated_keys = estimated_keys;
  stats_.access_rate = access_rate;
}

void BloomWorkloadProfiler::UpdateEstimatedKeys(uint64_t keys) {
  MutexLock lock(&mutex_);
  stats_.estimated_keys = keys;
}

// ============================================================================
// BloomCostModel Implementation
// ============================================================================

double BloomCostModel::CalculateFPRate(int bits_per_key) {
  // Approximate formula for standard Bloom filter false positive rate
  // FP_rate ≈ 0.6185^(bits_per_key)
  // This is derived from (0.5)^(ln(2) * bits_per_key)
  if (bits_per_key <= 0) return 1.0;
  if (bits_per_key >= 30) return 0.0;  // Effectively zero

  return std::pow(0.6185, bits_per_key);
}

double BloomCostModel::CalculateMemoryCost(
    int bits_per_key, const BloomWorkloadProfiler::Stats& stats) const {
  // Memory cost = bits_per_key * num_keys * memory_cost_weight
  // Convert to MB for reasonable scale
  double num_keys = static_cast<double>(stats.estimated_keys);
  double memory_mb = (bits_per_key * num_keys) / (8.0 * 1024.0 * 1024.0);
  return memory_mb * config_.memory_cost_weight;
}

double BloomCostModel::CalculateIOCost(
    int bits_per_key, const BloomWorkloadProfiler::Stats& stats) const {
  // I/O cost = false_positive_rate * access_rate * miss_rate * io_cost_weight
  double fp_rate = CalculateFPRate(bits_per_key);
  double unnecessary_ios = stats.access_rate * fp_rate * stats.miss_rate;
  return unnecessary_ios * config_.io_cost_weight;
}

double BloomCostModel::CalculateTotalCost(
    int bits_per_key, const BloomWorkloadProfiler::Stats& stats) const {
  double memory_cost = CalculateMemoryCost(bits_per_key, stats);
  double io_cost = CalculateIOCost(bits_per_key, stats);
  return memory_cost + io_cost;
}

// ============================================================================
// BloomOptimizer Implementation
// ============================================================================

int BloomOptimizer::FindOptimalBitsPerKey(
    const BloomWorkloadProfiler::Stats& stats, int min_bits, int max_bits) {
  if (min_bits > max_bits) {
    std::swap(min_bits, max_bits);
  }

  int best_bits = min_bits;
  double min_cost = std::numeric_limits<double>::max();

  for (int bits = min_bits; bits <= max_bits; ++bits) {
    double cost = cost_model_.CalculateTotalCost(bits, stats);

    if (cost < min_cost) {
      min_cost = cost;
      best_bits = bits;
    }
  }

  return best_bits;
}

int BloomOptimizer::FindOptimalBitsPerKeyGradient(
    const BloomWorkloadProfiler::Stats& stats, int min_bits, int max_bits) {
  if (min_bits > max_bits) {
    std::swap(min_bits, max_bits);
  }

  // Start from middle of range
  int bits = (min_bits + max_bits) / 2;

  // Gradient descent with max 10 iterations
  for (int iter = 0; iter < 10; ++iter) {
    double cost_current = cost_model_.CalculateTotalCost(bits, stats);

    // Check neighbors
    int bits_minus = std::max(min_bits, bits - 1);
    int bits_plus = std::min(max_bits, bits + 1);

    double cost_minus = cost_model_.CalculateTotalCost(bits_minus, stats);
    double cost_plus = cost_model_.CalculateTotalCost(bits_plus, stats);

    // Move in direction of lower cost
    if (cost_minus < cost_current && cost_minus <= cost_plus) {
      bits = bits_minus;
    } else if (cost_plus < cost_current) {
      bits = bits_plus;
    } else {
      // Converged
      break;
    }
  }

  return bits;
}

// ============================================================================
// AdaptiveBloomTuner Implementation
// ============================================================================

AdaptiveBloomTuner::AdaptiveBloomTuner(
    const BloomFilterAutoTuningOptions& options, SystemClock* clock,
    Statistics* stats)
    : options_(options),
      clock_(clock),
      statistics_(stats),
      optimizer_(BloomCostModel::Config{options.memory_cost_weight,
                                       options.io_cost_weight}),
      current_bits_per_key_(10),  // Start with default 10 bits/key
      last_update_time_us_(0) {
  if (clock_) {
    last_update_time_us_.store(clock_->NowMicros(),
                              std::memory_order_relaxed);
  }
}

bool AdaptiveBloomTuner::MaybeUpdateConfiguration() {
  if (!options_.enable_auto_tuning) {
    return false;
  }

  if (!clock_) {
    return false;
  }

  uint64_t now = clock_->NowMicros();
  uint64_t last_update = last_update_time_us_.load(std::memory_order_relaxed);
  uint64_t interval_us = options_.tuning_interval_ms * 1000;

  if (now - last_update < interval_us) {
    return false;  // Not time yet
  }

  // Collect workload statistics
  auto stats = profiler_.GetStats();

  // Ensure we have enough data to make a decision
  if (stats.total_gets < 100) {
    // Not enough data yet
    return false;
  }

  // Compute optimal bits_per_key
  int optimal_bits =
      optimizer_.FindOptimalBitsPerKey(stats, options_.min_bits_per_key,
                                      options_.max_bits_per_key);

  // Check memory budget constraint if set
  if (options_.max_bloom_memory_bytes > 0) {
    double memory_bytes =
        (optimal_bits * stats.estimated_keys) / 8.0;
    if (memory_bytes > options_.max_bloom_memory_bytes) {
      // Reduce bits_per_key to fit within budget
      optimal_bits = static_cast<int>(
          (options_.max_bloom_memory_bytes * 8.0) / stats.estimated_keys);
      optimal_bits = std::max(optimal_bits, options_.min_bits_per_key);
      optimal_bits = std::min(optimal_bits, options_.max_bits_per_key);
    }
  }

  int current = current_bits_per_key_.load(std::memory_order_relaxed);

  if (optimal_bits != current) {
    current_bits_per_key_.store(optimal_bits, std::memory_order_relaxed);
    last_update_time_us_.store(now, std::memory_order_relaxed);

    // Log the change if statistics are available
    if (statistics_) {
      // Record the update in statistics
      // Note: We would add specific statistics for this in the stats enum
    }

    return true;
  }

  last_update_time_us_.store(now, std::memory_order_relaxed);
  return false;
}

void AdaptiveBloomTuner::ForceUpdate() {
  // Reset last update time to force an update on next check
  last_update_time_us_.store(0, std::memory_order_relaxed);
  MaybeUpdateConfiguration();
}

}  // namespace ROCKSDB_NAMESPACE
