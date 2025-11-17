//  Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).

#include "db/db_impl/db_impl_wal_recovery_parallel.h"

#include "db/db_test_util.h"
#include "port/stack_trace.h"
#include "rocksdb/options.h"
#include "test_util/testharness.h"

namespace ROCKSDB_NAMESPACE {

class ParallelWALRecoveryTest : public DBTestBase {
 public:
  ParallelWALRecoveryTest()
      : DBTestBase("parallel_wal_recovery_test", /*env_do_fsync=*/false) {}

  void SetUp() override {
    DBTestBase::SetUp();
  }
};

// Test basic parallel recovery with single CF
TEST_F(ParallelWALRecoveryTest, BasicRecovery) {
  Options options = CurrentOptions();
  options.create_if_missing = true;
  options.parallel_wal_recovery = true;
  options.max_wal_recovery_threads = 4;
  DestroyAndReopen(options);

  // Write some data
  ASSERT_OK(Put("key1", "value1"));
  ASSERT_OK(Put("key2", "value2"));
  ASSERT_OK(Put("key3", "value3"));
  ASSERT_OK(Flush());

  // Write more data without flushing
  ASSERT_OK(Put("key4", "value4"));
  ASSERT_OK(Put("key5", "value5"));

  // Reopen the database (should trigger WAL recovery)
  Reopen(options);

  // Verify all data is present
  ASSERT_EQ("value1", Get("key1"));
  ASSERT_EQ("value2", Get("key2"));
  ASSERT_EQ("value3", Get("key3"));
  ASSERT_EQ("value4", Get("key4"));
  ASSERT_EQ("value5", Get("key5"));
}

// Test parallel recovery with multiple column families
TEST_F(ParallelWALRecoveryTest, MultiCFRecovery) {
  Options options = CurrentOptions();
  options.create_if_missing = true;
  options.parallel_wal_recovery = true;
  options.max_wal_recovery_threads = 4;

  CreateAndReopenWithCF({"cf1", "cf2", "cf3"}, options);

  // Write data to different CFs
  ASSERT_OK(Put(0, "key1", "value1"));
  ASSERT_OK(Put(1, "key2", "value2"));
  ASSERT_OK(Put(2, "key3", "value3"));
  ASSERT_OK(Put(3, "key4", "value4"));

  // Write more data without flushing
  ASSERT_OK(Put(0, "key5", "value5"));
  ASSERT_OK(Put(1, "key6", "value6"));
  ASSERT_OK(Put(2, "key7", "value7"));
  ASSERT_OK(Put(3, "key8", "value8"));

  // Reopen with all CFs (should trigger WAL recovery)
  ReopenWithColumnFamilies({"default", "cf1", "cf2", "cf3"}, options);

  // Verify all data is present in all CFs
  ASSERT_EQ("value1", Get(0, "key1"));
  ASSERT_EQ("value2", Get(1, "key2"));
  ASSERT_EQ("value3", Get(2, "key3"));
  ASSERT_EQ("value4", Get(3, "key4"));
  ASSERT_EQ("value5", Get(0, "key5"));
  ASSERT_EQ("value6", Get(1, "key6"));
  ASSERT_EQ("value7", Get(2, "key7"));
  ASSERT_EQ("value8", Get(3, "key8"));
}

// Test that parallel recovery can be disabled
TEST_F(ParallelWALRecoveryTest, DisabledParallelRecovery) {
  Options options = CurrentOptions();
  options.create_if_missing = true;
  options.parallel_wal_recovery = false;  // Explicitly disable
  DestroyAndReopen(options);

  // Write some data
  ASSERT_OK(Put("key1", "value1"));
  ASSERT_OK(Put("key2", "value2"));

  // Reopen (should use sequential recovery)
  Reopen(options);

  // Verify data is present
  ASSERT_EQ("value1", Get("key1"));
  ASSERT_EQ("value2", Get("key2"));
}

// Test recovery with large number of keys
TEST_F(ParallelWALRecoveryTest, LargeRecovery) {
  Options options = CurrentOptions();
  options.create_if_missing = true;
  options.parallel_wal_recovery = true;
  options.max_wal_recovery_threads = 8;
  DestroyAndReopen(options);

  // Write many keys
  const int num_keys = 1000;
  for (int i = 0; i < num_keys; i++) {
    ASSERT_OK(Put("key" + std::to_string(i), "value" + std::to_string(i)));
  }

  // Reopen to trigger recovery
  Reopen(options);

  // Verify all keys are present
  for (int i = 0; i < num_keys; i++) {
    ASSERT_EQ("value" + std::to_string(i), Get("key" + std::to_string(i)));
  }
}

// Test recovery with auto thread count (0 = use CPU cores)
TEST_F(ParallelWALRecoveryTest, AutoThreadCount) {
  Options options = CurrentOptions();
  options.create_if_missing = true;
  options.parallel_wal_recovery = true;
  options.max_wal_recovery_threads = 0;  // Auto-detect
  DestroyAndReopen(options);

  // Write some data
  ASSERT_OK(Put("key1", "value1"));
  ASSERT_OK(Put("key2", "value2"));

  // Reopen
  Reopen(options);

  // Verify data is present
  ASSERT_EQ("value1", Get("key1"));
  ASSERT_EQ("value2", Get("key2"));
}

// Test that parallel recovery works correctly with WriteBatch
TEST_F(ParallelWALRecoveryTest, WriteBatchRecovery) {
  Options options = CurrentOptions();
  options.create_if_missing = true;
  options.parallel_wal_recovery = true;
  options.max_wal_recovery_threads = 4;
  DestroyAndReopen(options);

  // Write batch with multiple operations
  WriteBatch batch;
  ASSERT_OK(batch.Put("key1", "value1"));
  ASSERT_OK(batch.Put("key2", "value2"));
  ASSERT_OK(batch.Delete("key3"));
  ASSERT_OK(batch.Put("key4", "value4"));
  ASSERT_OK(db_->Write(WriteOptions(), &batch));

  // Reopen
  Reopen(options);

  // Verify data
  ASSERT_EQ("value1", Get("key1"));
  ASSERT_EQ("value2", Get("key2"));
  ASSERT_EQ("NOT_FOUND", Get("key3"));
  ASSERT_EQ("value4", Get("key4"));
}

}  // namespace ROCKSDB_NAMESPACE

int main(int argc, char** argv) {
  ROCKSDB_NAMESPACE::port::InstallStackTraceHandler();
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
