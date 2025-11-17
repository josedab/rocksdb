//  Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).

#include "monitoring/lock_profiler.h"

#include "monitoring/instrumented_mutex.h"
#include "port/port.h"
#include "rocksdb/system_clock.h"
#include "test_util/testharness.h"

namespace ROCKSDB_NAMESPACE {

class LockProfilerTest : public testing::Test {
 public:
  LockProfilerTest() : profiler_() {}

  LockProfiler profiler_;
};

TEST_F(LockProfilerTest, BasicRecording) {
  profiler_.RecordLockAttempt("mutex1");
  profiler_.RecordLockAttempt("mutex1");
  profiler_.RecordLockAttempt("mutex2");

  profiler_.RecordWait("mutex1", 1000);
  profiler_.RecordWait("mutex1", 2000);
  profiler_.RecordWait("mutex2", 500);

  profiler_.RecordHold("mutex1", 100);
  profiler_.RecordHold("mutex1", 200);
  profiler_.RecordHold("mutex2", 50);

  auto stats = profiler_.GetTopContentionMutexes(10);
  ASSERT_EQ(2, stats.size());

  // mutex1 should be first (higher total wait time)
  ASSERT_EQ("mutex1", stats[0].mutex_name);
  ASSERT_EQ(2, stats[0].lock_count);
  ASSERT_EQ(2, stats[0].contention_count);
  ASSERT_EQ(3000, stats[0].total_wait_time_us);
  ASSERT_EQ(300, stats[0].total_hold_time_us);
  ASSERT_EQ(2000, stats[0].max_wait_time_us);

  // mutex2 should be second
  ASSERT_EQ("mutex2", stats[1].mutex_name);
  ASSERT_EQ(1, stats[1].lock_count);
  ASSERT_EQ(1, stats[1].contention_count);
  ASSERT_EQ(500, stats[1].total_wait_time_us);
  ASSERT_EQ(50, stats[1].total_hold_time_us);
  ASSERT_EQ(500, stats[1].max_wait_time_us);
}

TEST_F(LockProfilerTest, Reset) {
  profiler_.RecordLockAttempt("mutex1");
  profiler_.RecordWait("mutex1", 1000);

  auto stats = profiler_.GetTopContentionMutexes(10);
  ASSERT_EQ(1, stats.size());

  profiler_.Reset();

  stats = profiler_.GetTopContentionMutexes(10);
  ASSERT_EQ(0, stats.size());
}

TEST_F(LockProfilerTest, Disabled) {
  profiler_.SetEnabled(false);

  profiler_.RecordLockAttempt("mutex1");
  profiler_.RecordWait("mutex1", 1000);

  auto stats = profiler_.GetTopContentionMutexes(10);
  ASSERT_EQ(0, stats.size());

  profiler_.SetEnabled(true);
  profiler_.RecordLockAttempt("mutex2");

  stats = profiler_.GetTopContentionMutexes(10);
  ASSERT_EQ(1, stats.size());
  ASSERT_EQ("mutex2", stats[0].mutex_name);
}

TEST_F(LockProfilerTest, Sampling) {
  profiler_.SetSamplingRate(100);  // 1% sampling

  // Record 100 lock attempts
  for (int i = 0; i < 100; i++) {
    profiler_.RecordLockAttempt("mutex1");
  }

  auto stats = profiler_.GetTopContentionMutexes(10);
  ASSERT_EQ(1, stats.size());
  // Should have sampled approximately 1 time (could be 0-2 due to sampling)
  ASSERT_GE(stats[0].lock_count, 0);
  ASSERT_LE(stats[0].lock_count, 10);  // Allow some variance
}

TEST_F(LockProfilerTest, TopK) {
  // Create 20 mutexes with different wait times
  for (int i = 0; i < 20; i++) {
    std::string name = "mutex" + std::to_string(i);
    profiler_.RecordLockAttempt(name);
    profiler_.RecordWait(name, i * 100);  // Wait time proportional to index
  }

  // Get top 5
  auto stats = profiler_.GetTopContentionMutexes(5);
  ASSERT_EQ(5, stats.size());

  // Should be sorted by total wait time (descending)
  ASSERT_EQ("mutex19", stats[0].mutex_name);
  ASSERT_EQ("mutex18", stats[1].mutex_name);
  ASSERT_EQ("mutex17", stats[2].mutex_name);
  ASSERT_EQ("mutex16", stats[3].mutex_name);
  ASSERT_EQ("mutex15", stats[4].mutex_name);
}

TEST_F(LockProfilerTest, HelperMethods) {
  profiler_.RecordLockAttempt("mutex1");
  profiler_.RecordLockAttempt("mutex1");
  profiler_.RecordWait("mutex1", 1000);
  profiler_.RecordHold("mutex1", 500);
  profiler_.RecordHold("mutex1", 300);

  auto stats = profiler_.GetTopContentionMutexes(1);
  ASSERT_EQ(1, stats.size());

  // Test GetContentionRate: 1 contention out of 2 attempts = 0.5
  ASSERT_DOUBLE_EQ(0.5, stats[0].GetContentionRate());

  // Test GetAvgWaitTimeUs: 1000 / 1 = 1000
  ASSERT_EQ(1000, stats[0].GetAvgWaitTimeUs());

  // Test GetAvgHoldTimeUs: (500 + 300) / 2 = 400
  ASSERT_EQ(400, stats[0].GetAvgHoldTimeUs());
}

class InstrumentedMutexProfilerTest : public testing::Test {
 public:
  InstrumentedMutexProfilerTest()
      : clock_(SystemClock::Default()),
        profiler_(),
        mutex_(clock_.get()) {}

  std::shared_ptr<SystemClock> clock_;
  LockProfiler profiler_;
  InstrumentedMutex mutex_;
};

TEST_F(InstrumentedMutexProfilerTest, BasicProfiling) {
  mutex_.SetLockProfiler(&profiler_, "test_mutex");

  // Lock and unlock
  mutex_.Lock();
  clock_->SleepForMicroseconds(100);
  mutex_.Unlock();

  mutex_.Lock();
  clock_->SleepForMicroseconds(50);
  mutex_.Unlock();

  auto stats = profiler_.GetTopContentionMutexes(1);
  ASSERT_EQ(1, stats.size());
  ASSERT_EQ("test_mutex", stats[0].mutex_name);
  ASSERT_EQ(2, stats[0].lock_count);
  ASSERT_GE(stats[0].total_hold_time_us, 150);  // At least 150us total
}

}  // namespace ROCKSDB_NAMESPACE

int main(int argc, char** argv) {
  ROCKSDB_NAMESPACE::port::InstallStackTraceHandler();
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
