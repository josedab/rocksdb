// Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).

// This example demonstrates how to use RocksDB's lock profiler to identify
// mutex contention hotspots in your application.

#include <iostream>
#include <string>

#include "rocksdb/db.h"
#include "rocksdb/options.h"

using namespace ROCKSDB_NAMESPACE;

int main() {
  DB* db;
  Options options;

  // Enable lock profiling
  options.enable_lock_profiling = true;

  // Set sampling rate (1 = 100% sampling, 100 = 1% sampling)
  // Higher sampling rates reduce overhead but provide less detail
  options.lock_profiling_sample_rate = 1;  // Profile all lock operations

  options.create_if_missing = true;

  // Open database
  Status s = DB::Open(options, "/tmp/lock_profiler_example", &db);
  if (!s.ok()) {
    std::cerr << "Failed to open database: " << s.ToString() << std::endl;
    return 1;
  }

  std::cout << "Lock profiling is enabled. Performing sample operations..."
            << std::endl;

  // Perform some operations that will acquire locks
  for (int i = 0; i < 100; i++) {
    std::string key = "key" + std::to_string(i);
    std::string value = "value" + std::to_string(i);
    s = db->Put(WriteOptions(), key, value);
    if (!s.ok()) {
      std::cerr << "Put failed: " << s.ToString() << std::endl;
    }
  }

  // Flush to trigger more lock activity
  s = db->Flush(FlushOptions());
  if (!s.ok()) {
    std::cerr << "Flush failed: " << s.ToString() << std::endl;
  }

  // Get lock contention statistics (top 10 mutexes)
  std::vector<LockStats> stats = db->GetLockContentionStats(10);

  std::cout << "\n=== Lock Contention Statistics ===" << std::endl;
  std::cout << "Total mutexes tracked: " << stats.size() << std::endl;
  std::cout << "\nTop contended mutexes:\n" << std::endl;

  for (const auto& s : stats) {
    std::cout << "Mutex: " << s.mutex_name << std::endl;
    std::cout << "  Lock attempts:     " << s.lock_count << std::endl;
    std::cout << "  Contentions:       " << s.contention_count << std::endl;
    std::cout << "  Contention rate:   "
              << (s.GetContentionRate() * 100.0) << "%" << std::endl;
    std::cout << "  Total wait time:   " << s.total_wait_time_us << " us"
              << std::endl;
    std::cout << "  Avg wait time:     " << s.GetAvgWaitTimeUs() << " us"
              << std::endl;
    std::cout << "  Max wait time:     " << s.max_wait_time_us << " us"
              << std::endl;
    std::cout << "  Total hold time:   " << s.total_hold_time_us << " us"
              << std::endl;
    std::cout << "  Avg hold time:     " << s.GetAvgHoldTimeUs() << " us"
              << std::endl;
    std::cout << std::endl;
  }

  // You can reset the profiler to start fresh
  std::cout << "Resetting profiler..." << std::endl;
  db->ResetLockProfiler();

  // Verify reset
  stats = db->GetLockContentionStats(10);
  std::cout << "After reset, tracked mutexes: " << stats.size() << std::endl;

  // Perform more operations to demonstrate fresh tracking
  for (int i = 100; i < 150; i++) {
    std::string key = "key" + std::to_string(i);
    std::string value = "value" + std::to_string(i);
    db->Put(WriteOptions(), key, value);
  }

  stats = db->GetLockContentionStats(10);
  std::cout << "After more operations, tracked mutexes: " << stats.size()
            << std::endl;

  delete db;

  std::cout << "\nExample completed successfully!" << std::endl;
  std::cout << "\nInterpretation tips:" << std::endl;
  std::cout << "- High contention rate indicates frequent waiting for locks"
            << std::endl;
  std::cout << "- High avg wait time suggests lock is held for long periods"
            << std::endl;
  std::cout << "- Focus optimization on mutexes with highest total wait time"
            << std::endl;

  return 0;
}
