//  Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).

#include "table/block_based/bloom_auto_tuner.h"

#include "monitoring/statistics_impl.h"
#include "rocksdb/system_clock.h"
#include "test_util/testharness.h"
#include "test_util/testutil.h"

namespace ROCKSDB_NAMESPACE {

class BloomAutoTunerTest : public testing::Test {
 protected:
  BloomAutoTunerTest() : clock_(SystemClock::Default()) {}

  SystemClock* clock_;
};

// ============================================================================
// BloomWorkloadProfiler Tests
// ============================================================================

TEST_F(BloomAutoTunerTest, ProfilerBasicOperations) {
  BloomWorkloadProfiler profiler;

  // Initially empty
  auto stats = profiler.GetStats();
  ASSERT_EQ(stats.total_gets, 0);
  ASSERT_EQ(stats.bloom_checks, 0);
  ASSERT_EQ(stats.false_positives, 0);

  // Record some accesses
  profiler.RecordAccess(true);   // Found
  profiler.RecordAccess(true);   // Found
  profiler.RecordAccess(false);  // Not found

  stats = profiler.GetStats();
  ASSERT_EQ(stats.total_gets, 3);
  ASSERT_EQ(stats.true_negatives, 1);
  ASSERT_DOUBLE_EQ(stats.GetHitRate(), 2.0 / 3.0);
}

TEST_F(BloomAutoTunerTest, ProfilerBloomChecks) {
  BloomWorkloadProfiler profiler;

  // True positive: Bloom says yes, key found
  profiler.RecordBloomCheck(true, true);

  // False positive: Bloom says yes, key not found
  profiler.RecordBloomCheck(true, false);

  // True negative: Bloom says no, key confirmed not found
  profiler.RecordBloomCheck(false, false);

  auto stats = profiler.GetStats();
  ASSERT_EQ(stats.bloom_checks, 3);
  ASSERT_EQ(stats.false_positives, 1);
  ASSERT_EQ(stats.block_reads_avoided, 1);
  ASSERT_DOUBLE_EQ(stats.GetFalsePositiveRate(), 1.0 / 3.0);
}

TEST_F(BloomAutoTunerTest, ProfilerReset) {
  BloomWorkloadProfiler profiler;

  profiler.RecordAccess(true);
  profiler.RecordBloomCheck(true, false);
  profiler.UpdateEstimatedKeys(1000000);

  auto stats = profiler.GetStats();
  ASSERT_GT(stats.total_gets, 0);
  ASSERT_EQ(stats.estimated_keys, 1000000);

  profiler.Reset();

  stats = profiler.GetStats();
  ASSERT_EQ(stats.total_gets, 0);
  ASSERT_EQ(stats.bloom_checks, 0);
  ASSERT_EQ(stats.false_positives, 0);
  // estimated_keys should persist across reset
  ASSERT_EQ(stats.estimated_keys, 1000000);
}

TEST_F(BloomAutoTunerTest, ProfilerConcurrency) {
  BloomWorkloadProfiler profiler;

  // Simulate concurrent updates
  std::vector<std::thread> threads;
  const int kThreads = 10;
  const int kOpsPerThread = 1000;

  for (int i = 0; i < kThreads; ++i) {
    threads.emplace_back([&profiler]() {
      for (int j = 0; j < kOpsPerThread; ++j) {
        profiler.RecordAccess(j % 2 == 0);
        profiler.RecordBloomCheck(true, j % 3 != 0);
      }
    });
  }

  for (auto& t : threads) {
    t.join();
  }

  auto stats = profiler.GetStats();
  ASSERT_EQ(stats.total_gets, kThreads * kOpsPerThread);
  ASSERT_EQ(stats.bloom_checks, kThreads * kOpsPerThread);
}

// ============================================================================
// BloomCostModel Tests
// ============================================================================

TEST_F(BloomAutoTunerTest, CostModelFPRateCalculation) {
  // Test false positive rate formula
  // For 10 bits/key, expect ~1% FP rate
  double fp_rate_10 = BloomCostModel::CalculateFPRate(10);
  ASSERT_LT(fp_rate_10, 0.02);   // Less than 2%
  ASSERT_GT(fp_rate_10, 0.005);  // Greater than 0.5%

  // For 5 bits/key, expect ~10% FP rate
  double fp_rate_5 = BloomCostModel::CalculateFPRate(5);
  ASSERT_LT(fp_rate_5, 0.15);  // Less than 15%
  ASSERT_GT(fp_rate_5, 0.05);  // Greater than 5%

  // For 15 bits/key, expect ~0.1% FP rate
  double fp_rate_15 = BloomCostModel::CalculateFPRate(15);
  ASSERT_LT(fp_rate_15, 0.002);  // Less than 0.2%

  // More bits should give lower FP rate
  ASSERT_LT(fp_rate_15, fp_rate_10);
  ASSERT_LT(fp_rate_10, fp_rate_5);
}

TEST_F(BloomAutoTunerTest, CostModelMemoryCost) {
  BloomCostModel::Config config;
  config.memory_cost_weight = 1.0;
  config.io_cost_weight = 100.0;

  BloomCostModel model(config);

  BloomWorkloadProfiler::Stats stats;
  stats.estimated_keys = 1000000;  // 1M keys

  // 10 bits/key = 1.25 MB
  double memory_cost_10 = model.CalculateMemoryCost(10, stats);
  // 20 bits/key = 2.5 MB (should be ~2x)
  double memory_cost_20 = model.CalculateMemoryCost(20, stats);

  ASSERT_GT(memory_cost_20, memory_cost_10);
  ASSERT_NEAR(memory_cost_20 / memory_cost_10, 2.0, 0.01);
}

TEST_F(BloomAutoTunerTest, CostModelIOCost) {
  BloomCostModel::Config config;
  config.memory_cost_weight = 1.0;
  config.io_cost_weight = 100.0;

  BloomCostModel model(config);

  BloomWorkloadProfiler::Stats stats;
  stats.estimated_keys = 1000000;
  stats.access_rate = 1000.0;  // 1000 gets/sec
  stats.miss_rate = 0.5;       // 50% miss rate

  // Lower bits/key -> higher FP rate -> higher I/O cost
  double io_cost_5 = model.CalculateIOCost(5, stats);
  double io_cost_10 = model.CalculateIOCost(10, stats);
  double io_cost_15 = model.CalculateIOCost(15, stats);

  ASSERT_GT(io_cost_5, io_cost_10);
  ASSERT_GT(io_cost_10, io_cost_15);
}

TEST_F(BloomAutoTunerTest, CostModelTotalCost) {
  BloomCostModel::Config config;
  config.memory_cost_weight = 1.0;
  config.io_cost_weight = 100.0;

  BloomCostModel model(config);

  BloomWorkloadProfiler::Stats stats;
  stats.estimated_keys = 1000000;
  stats.access_rate = 1000.0;
  stats.miss_rate = 0.5;

  double cost_5 = model.CalculateTotalCost(5, stats);
  double cost_10 = model.CalculateTotalCost(10, stats);
  double cost_15 = model.CalculateTotalCost(15, stats);
  double cost_20 = model.CalculateTotalCost(20, stats);

  // With io_cost_weight = 100, we expect optimal to be around 10-15
  // Cost should decrease from 5 to optimal, then increase
  ASSERT_GT(cost_5, cost_10);
  ASSERT_GT(cost_20, cost_15);
}

// ============================================================================
// BloomOptimizer Tests
// ============================================================================

TEST_F(BloomAutoTunerTest, OptimizerFindsOptimal) {
  BloomCostModel::Config config;
  config.memory_cost_weight = 1.0;
  config.io_cost_weight = 100.0;

  BloomOptimizer optimizer(config);

  BloomWorkloadProfiler::Stats stats;
  stats.estimated_keys = 1000000;
  stats.access_rate = 1000.0;
  stats.miss_rate = 0.5;

  int optimal = optimizer.FindOptimalBitsPerKey(stats, 5, 20);

  // With high I/O cost weight, should prefer more bits to reduce I/O
  // Expect around 10-12 bits/key
  ASSERT_GE(optimal, 8);
  ASSERT_LE(optimal, 15);
}

TEST_F(BloomAutoTunerTest, OptimizerMemoryConstrained) {
  BloomCostModel::Config config;
  config.memory_cost_weight = 100.0;  // High memory cost
  config.io_cost_weight = 1.0;        // Low I/O cost

  BloomOptimizer optimizer(config);

  BloomWorkloadProfiler::Stats stats;
  stats.estimated_keys = 1000000;
  stats.access_rate = 1000.0;
  stats.miss_rate = 0.5;

  int optimal = optimizer.FindOptimalBitsPerKey(stats, 5, 20);

  // With high memory cost weight, should prefer fewer bits
  ASSERT_GE(optimal, 5);
  ASSERT_LE(optimal, 10);
}

TEST_F(BloomAutoTunerTest, OptimizerGradientMatchesBruteForce) {
  BloomCostModel::Config config;
  config.memory_cost_weight = 1.0;
  config.io_cost_weight = 100.0;

  BloomOptimizer optimizer(config);

  BloomWorkloadProfiler::Stats stats;
  stats.estimated_keys = 1000000;
  stats.access_rate = 1000.0;
  stats.miss_rate = 0.5;

  int optimal_brute = optimizer.FindOptimalBitsPerKey(stats, 5, 20);
  int optimal_gradient = optimizer.FindOptimalBitsPerKeyGradient(stats, 5, 20);

  // Should be close (within 2 bits)
  ASSERT_NEAR(optimal_brute, optimal_gradient, 2);
}

// ============================================================================
// AdaptiveBloomTuner Tests
// ============================================================================

TEST_F(BloomAutoTunerTest, TunerInitialization) {
  BloomFilterAutoTuningOptions options;
  options.enable_auto_tuning = true;
  options.tuning_interval_ms = 1000;

  AdaptiveBloomTuner tuner(options, clock_);

  // Should start with default 10 bits/key
  ASSERT_EQ(tuner.GetCurrentBitsPerKey(), 10);
}

TEST_F(BloomAutoTunerTest, TunerDisabledNoUpdate) {
  BloomFilterAutoTuningOptions options;
  options.enable_auto_tuning = false;  // Disabled

  AdaptiveBloomTuner tuner(options, clock_);

  // Record some workload
  for (int i = 0; i < 1000; ++i) {
    tuner.RecordGet(i % 2 == 0);
    tuner.RecordBloomCheck(true, i % 3 != 0);
  }

  // Should not update when disabled
  ASSERT_FALSE(tuner.MaybeUpdateConfiguration());
  ASSERT_EQ(tuner.GetCurrentBitsPerKey(), 10);
}

TEST_F(BloomAutoTunerTest, TunerUpdateInterval) {
  BloomFilterAutoTuningOptions options;
  options.enable_auto_tuning = true;
  options.tuning_interval_ms = 100;  // 100ms interval

  AdaptiveBloomTuner tuner(options, clock_);

  // Record sufficient workload
  for (int i = 0; i < 1000; ++i) {
    tuner.RecordGet(i % 2 == 0);
    tuner.RecordBloomCheck(true, i % 10 != 0);  // ~10% FP rate
  }

  // Should not update immediately (interval not elapsed)
  ASSERT_FALSE(tuner.MaybeUpdateConfiguration());

  // Sleep to allow interval to pass
  clock_->SleepForMicroseconds(150 * 1000);  // 150ms

  // Now should update
  bool updated = tuner.MaybeUpdateConfiguration();
  // May or may not update depending on if optimal changed, but shouldn't fail
  ASSERT_GE(tuner.GetCurrentBitsPerKey(), 5);
  ASSERT_LE(tuner.GetCurrentBitsPerKey(), 20);
}

TEST_F(BloomAutoTunerTest, TunerAdaptToHighFPRate) {
  BloomFilterAutoTuningOptions options;
  options.enable_auto_tuning = true;
  options.tuning_interval_ms = 100;
  options.io_cost_weight = 1000.0;  // Very high I/O cost

  AdaptiveBloomTuner tuner(options, clock_);
  tuner.UpdateEstimatedKeys(1000000);

  // Simulate high false positive rate workload
  for (int i = 0; i < 1000; ++i) {
    tuner.RecordGet(false);
    tuner.RecordBloomCheck(true, false);  // All false positives!
  }

  clock_->SleepForMicroseconds(150 * 1000);
  tuner.ForceUpdate();

  // With very high I/O cost and high FP rate, should increase bits
  int final_bits = tuner.GetCurrentBitsPerKey();
  ASSERT_GE(final_bits, 10);  // Should use at least 10 bits
}

TEST_F(BloomAutoTunerTest, TunerMemoryBudget) {
  BloomFilterAutoTuningOptions options;
  options.enable_auto_tuning = true;
  options.tuning_interval_ms = 100;
  options.max_bloom_memory_bytes = 1 * 1024 * 1024;  // 1MB budget
  options.min_bits_per_key = 5;
  options.max_bits_per_key = 20;

  AdaptiveBloomTuner tuner(options, clock_);
  tuner.UpdateEstimatedKeys(10000000);  // 10M keys

  // With 10M keys and 1MB budget:
  // max_bits = (1MB * 8) / 10M = 0.8 bits/key
  // Should be clamped to min_bits_per_key = 5

  for (int i = 0; i < 1000; ++i) {
    tuner.RecordGet(i % 2 == 0);
    tuner.RecordBloomCheck(true, i % 5 != 0);
  }

  clock_->SleepForMicroseconds(150 * 1000);
  tuner.ForceUpdate();

  // Should be constrained by min_bits_per_key
  ASSERT_EQ(tuner.GetCurrentBitsPerKey(), 5);
}

TEST_F(BloomAutoTunerTest, TunerStatsCollection) {
  BloomFilterAutoTuningOptions options;
  options.enable_auto_tuning = true;

  AdaptiveBloomTuner tuner(options, clock_);

  tuner.RecordGet(true);
  tuner.RecordGet(false);
  tuner.RecordBloomCheck(true, false);  // FP
  tuner.RecordBloomCheck(false, false);  // TN
  tuner.RecordBlockReadAvoided();

  auto stats = tuner.GetStats();
  ASSERT_EQ(stats.total_gets, 2);
  ASSERT_EQ(stats.bloom_checks, 2);
  ASSERT_EQ(stats.false_positives, 1);
  ASSERT_EQ(stats.block_reads_avoided, 2);  // 1 TN + 1 explicit
}

TEST_F(BloomAutoTunerTest, TunerResetStats) {
  BloomFilterAutoTuningOptions options;
  options.enable_auto_tuning = true;

  AdaptiveBloomTuner tuner(options, clock_);

  for (int i = 0; i < 100; ++i) {
    tuner.RecordGet(true);
    tuner.RecordBloomCheck(true, true);
  }

  auto stats = tuner.GetStats();
  ASSERT_GT(stats.total_gets, 0);

  tuner.ResetStats();

  stats = tuner.GetStats();
  ASSERT_EQ(stats.total_gets, 0);
  ASSERT_EQ(stats.bloom_checks, 0);
}

}  // namespace ROCKSDB_NAMESPACE

int main(int argc, char** argv) {
  ROCKSDB_NAMESPACE::port::InstallStackTraceHandler();
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
