//  Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).

#include "db/adaptive_compaction/adaptive_compaction_trigger.h"
#include "db/adaptive_compaction/gradual_write_controller.h"
#include "db/adaptive_compaction/rate_tracker.h"
#include "db/adaptive_compaction/stall_predictor.h"
#include "db/adaptive_compaction/workload_monitor.h"
#include "rocksdb/system_clock.h"
#include "test_util/testharness.h"
#include "test_util/testutil.h"

namespace ROCKSDB_NAMESPACE {

class AdaptiveCompactionTest : public testing::Test {
 public:
  AdaptiveCompactionTest() : clock_(SystemClock::Default()) {}

 protected:
  SystemClock* clock_;
};

// Test RateTracker
TEST_F(AdaptiveCompactionTest, RateTrackerBasic) {
  RateTracker tracker(clock_, 1000000);  // 1 second window

  // Initially, rate should be 0
  ASSERT_EQ(tracker.GetRate(), 0.0);

  // Record some events
  tracker.Record(100);
  tracker.Record(100);
  tracker.Record(100);

  // Rate should be non-zero
  ASSERT_GT(tracker.GetRate(), 0.0);

  // Reset should clear everything
  tracker.Reset();
  ASSERT_EQ(tracker.GetRate(), 0.0);
}

TEST_F(AdaptiveCompactionTest, RateTrackerTrend) {
  RateTracker tracker(clock_, 2000000);  // 2 second window

  // Record increasing values
  for (int i = 0; i < 10; i++) {
    tracker.Record(100 * (i + 1));
    clock_->SleepForMicroseconds(100000);  // 0.1 second
  }

  // Trend should be positive (increasing)
  double trend = tracker.GetTrend();
  ASSERT_GT(trend, 0.0);
}

// Test WorkloadMonitor
TEST_F(AdaptiveCompactionTest, WorkloadMonitorBasic) {
  WorkloadMonitor monitor(clock_);

  // Initially, all metrics should be 0
  auto metrics = monitor.GetMetrics();
  ASSERT_EQ(metrics.write_ops_per_sec, 0.0);
  ASSERT_EQ(metrics.l0_file_count, 0);

  // Record some writes
  monitor.RecordWrite(1024);
  monitor.RecordWrite(2048);

  // Update L0 count
  monitor.UpdateL0FileCount(5);

  // Get updated metrics
  metrics = monitor.GetMetrics();
  ASSERT_GT(metrics.write_mb_per_sec, 0.0);
  ASSERT_EQ(metrics.l0_file_count, 5);
}

TEST_F(AdaptiveCompactionTest, WorkloadMonitorL0Growth) {
  WorkloadMonitor monitor(clock_);

  monitor.UpdateL0FileCount(5);
  clock_->SleepForMicroseconds(1000000);  // 1 second
  monitor.UpdateL0FileCount(10);

  auto metrics = monitor.GetMetrics();
  // L0 grew from 5 to 10 in 1 second, so growth rate should be ~5 files/sec
  ASSERT_GT(metrics.l0_growth_rate, 0.0);
}

// Test SimpleStallPredictor
TEST_F(AdaptiveCompactionTest, SimpleStallPredictorNoStall) {
  SimpleStallPredictor predictor(36, 64, 64);  // stop_trigger=36, memtable=64MB, sst=64MB

  WorkloadMonitor::Metrics metrics;
  metrics.l0_file_count = 10;  // Far from threshold
  metrics.write_mb_per_sec = 10.0;
  metrics.compaction_mb_per_sec = 20.0;  // Compaction keeping up

  double time_to_stall = predictor.PredictTimeToStall(metrics);

  // Should predict no stall (infinity or very large value)
  ASSERT_GT(time_to_stall, 100.0);
}

TEST_F(AdaptiveCompactionTest, SimpleStallPredictorImminent) {
  SimpleStallPredictor predictor(36, 64, 64);

  WorkloadMonitor::Metrics metrics;
  metrics.l0_file_count = 35;  // Very close to threshold
  metrics.write_mb_per_sec = 100.0;
  metrics.compaction_mb_per_sec = 10.0;  // Compaction falling behind

  double time_to_stall = predictor.PredictTimeToStall(metrics);

  // Should predict imminent stall
  ASSERT_GT(time_to_stall, 0.0);
  ASSERT_LT(time_to_stall, 60.0);  // Less than 1 minute
}

TEST_F(AdaptiveCompactionTest, SimpleStallPredictorAlreadyStalled) {
  SimpleStallPredictor predictor(36, 64, 64);

  WorkloadMonitor::Metrics metrics;
  metrics.l0_file_count = 40;  // Already over threshold

  double time_to_stall = predictor.PredictTimeToStall(metrics);

  // Should predict immediate stall
  ASSERT_EQ(time_to_stall, 0.0);
}

// Test AdaptiveCompactionTrigger
TEST_F(AdaptiveCompactionTest, AdaptiveCompactionTriggerActions) {
  AdaptiveCompactionOptions options;
  options.emergency_margin_sec = 5.0;
  options.proactive_margin_sec = 30.0;
  options.soft_limit_margin_sec = 60.0;

  auto predictor = std::make_unique<SimpleStallPredictor>(36, 64, 64);
  AdaptiveCompactionTrigger trigger(options, std::move(predictor));

  WorkloadMonitor::Metrics metrics;

  // Test emergency action
  metrics.l0_file_count = 35;
  metrics.write_mb_per_sec = 1000.0;
  metrics.compaction_mb_per_sec = 10.0;

  auto action = trigger.DecideAction(metrics);
  ASSERT_EQ(action, AdaptiveCompactionTrigger::Action::kEmergency);

  // Test proactive action
  metrics.l0_file_count = 25;
  metrics.write_mb_per_sec = 100.0;
  metrics.compaction_mb_per_sec = 50.0;

  action = trigger.DecideAction(metrics);
  ASSERT_TRUE(action == AdaptiveCompactionTrigger::Action::kTriggerCompaction ||
              action == AdaptiveCompactionTrigger::Action::kSoftLimit);

  // Test no action needed
  metrics.l0_file_count = 5;
  metrics.write_mb_per_sec = 10.0;
  metrics.compaction_mb_per_sec = 50.0;

  action = trigger.DecideAction(metrics);
  ASSERT_EQ(action, AdaptiveCompactionTrigger::Action::kNone);
}

// Test GradualWriteController
TEST_F(AdaptiveCompactionTest, GradualWriteControllerDelay) {
  AdaptiveCompactionOptions options;
  options.enable_gradual_slowdown = true;
  options.soft_limit_margin_sec = 60.0;
  options.max_write_delay_micros = 100;

  GradualWriteController controller(options);

  // No delay when far from stall
  uint64_t delay = controller.CalculateWriteDelayMicros(100.0);
  ASSERT_EQ(delay, 0);

  // Some delay when approaching stall
  delay = controller.CalculateWriteDelayMicros(30.0);
  ASSERT_GT(delay, 0);
  ASSERT_LE(delay, options.max_write_delay_micros);

  // Max delay when very close to stall
  delay = controller.CalculateWriteDelayMicros(0.0);
  ASSERT_EQ(delay, options.max_write_delay_micros);
}

TEST_F(AdaptiveCompactionTest, GradualWriteControllerDisabled) {
  AdaptiveCompactionOptions options;
  options.enable_gradual_slowdown = false;

  GradualWriteController controller(options);

  // Should always return 0 when disabled
  ASSERT_EQ(controller.CalculateWriteDelayMicros(0.0), 0);
  ASSERT_EQ(controller.CalculateWriteDelayMicros(30.0), 0);
}

}  // namespace ROCKSDB_NAMESPACE

int main(int argc, char** argv) {
  ROCKSDB_NAMESPACE::port::InstallStackTraceHandler();
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
