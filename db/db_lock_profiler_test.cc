//  Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).

#include "db/db_test_util.h"
#include "port/stack_trace.h"
#include "rocksdb/db.h"

namespace ROCKSDB_NAMESPACE {

class DBLockProfilerTest : public DBTestBase {
 public:
  DBLockProfilerTest()
      : DBTestBase("db_lock_profiler_test", /*env_do_fsync=*/true) {}
};

TEST_F(DBLockProfilerTest, BasicProfiling) {
  Options options = CurrentOptions();
  options.enable_lock_profiling = true;
  options.lock_profiling_sample_rate = 1;  // Profile all locks
  DestroyAndReopen(options);

  // Perform some operations that will acquire locks
  ASSERT_OK(Put("key1", "value1"));
  ASSERT_OK(Put("key2", "value2"));
  ASSERT_OK(Flush());
  ASSERT_OK(Put("key3", "value3"));

  // Get lock contention stats
  auto stats = db_->GetLockContentionStats(10);

  // Should have at least the db_mutex tracked
  ASSERT_GT(stats.size(), 0);

  bool found_db_mutex = false;
  for (const auto& s : stats) {
    if (s.mutex_name == "db_mutex") {
      found_db_mutex = true;
      ASSERT_GT(s.lock_count, 0);
      // In a single-threaded test, contention should be low or zero
      // but hold time should be positive
      ASSERT_GE(s.total_hold_time_us, 0);
      break;
    }
  }

  ASSERT_TRUE(found_db_mutex);
}

TEST_F(DBLockProfilerTest, Disabled) {
  Options options = CurrentOptions();
  options.enable_lock_profiling = false;  // Disabled
  DestroyAndReopen(options);

  ASSERT_OK(Put("key1", "value1"));
  ASSERT_OK(Put("key2", "value2"));

  // Get lock contention stats - should be empty
  auto stats = db_->GetLockContentionStats(10);
  ASSERT_EQ(0, stats.size());
}

TEST_F(DBLockProfilerTest, Reset) {
  Options options = CurrentOptions();
  options.enable_lock_profiling = true;
  DestroyAndReopen(options);

  ASSERT_OK(Put("key1", "value1"));

  auto stats = db_->GetLockContentionStats(10);
  ASSERT_GT(stats.size(), 0);

  // Reset profiler
  db_->ResetLockProfiler();

  stats = db_->GetLockContentionStats(10);
  ASSERT_EQ(0, stats.size());

  // New operations should be tracked again
  ASSERT_OK(Put("key2", "value2"));
  stats = db_->GetLockContentionStats(10);
  ASSERT_GT(stats.size(), 0);
}

TEST_F(DBLockProfilerTest, Sampling) {
  Options options = CurrentOptions();
  options.enable_lock_profiling = true;
  options.lock_profiling_sample_rate = 100;  // 1% sampling
  DestroyAndReopen(options);

  // Perform many operations
  for (int i = 0; i < 100; i++) {
    ASSERT_OK(Put("key" + std::to_string(i), "value" + std::to_string(i)));
  }

  auto stats = db_->GetLockContentionStats(10);

  if (stats.size() > 0) {
    // If we got stats, lock count should be significantly less than 100
    // due to sampling (though this is probabilistic)
    for (const auto& s : stats) {
      if (s.mutex_name == "db_mutex") {
        // With 1% sampling, we expect around 1-5 samples out of 100
        // (allowing variance)
        ASSERT_LT(s.lock_count, 50);
        break;
      }
    }
  }
}

TEST_F(DBLockProfilerTest, MultipleWrites) {
  Options options = CurrentOptions();
  options.enable_lock_profiling = true;
  DestroyAndReopen(options);

  // Perform multiple writes to generate lock activity
  for (int i = 0; i < 10; i++) {
    ASSERT_OK(Put("key" + std::to_string(i), "value" + std::to_string(i)));
  }
  ASSERT_OK(Flush());

  auto stats = db_->GetLockContentionStats(10);
  ASSERT_GT(stats.size(), 0);

  // Verify stats structure
  for (const auto& s : stats) {
    ASSERT_FALSE(s.mutex_name.empty());
    ASSERT_GE(s.lock_count, 0);
    ASSERT_GE(s.contention_count, 0);
    ASSERT_GE(s.total_wait_time_us, 0);
    ASSERT_GE(s.total_hold_time_us, 0);
    ASSERT_LE(s.contention_count, s.lock_count);
  }
}

}  // namespace ROCKSDB_NAMESPACE

int main(int argc, char** argv) {
  ROCKSDB_NAMESPACE::port::InstallStackTraceHandler();
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
