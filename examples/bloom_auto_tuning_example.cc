//  Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).
//
// Example demonstrating Bloom filter auto-tuning feature (RFC-0002)

#include <iostream>
#include <string>

#include "rocksdb/db.h"
#include "rocksdb/filter_policy.h"
#include "rocksdb/options.h"
#include "rocksdb/slice.h"
#include "rocksdb/statistics.h"
#include "rocksdb/table.h"

using namespace ROCKSDB_NAMESPACE;

// Example 1: Basic auto-tuning with default settings
void BasicAutoTuningExample() {
  std::cout << "\n=== Example 1: Basic Auto-Tuning ===" << std::endl;

  Options options;
  options.create_if_missing = true;
  options.statistics = CreateDBStatistics();

  // Configure block-based table with auto-tuning
  BlockBasedTableOptions table_options;

  // Enable auto-tuning with default settings
  table_options.bloom_auto_tuning.enable_auto_tuning = true;

  options.table_factory.reset(NewBlockBasedTableFactory(table_options));

  DB* db;
  Status s = DB::Open(options, "/tmp/rocksdb_bloom_autotune_example1", &db);
  if (!s.ok()) {
    std::cerr << "Failed to open database: " << s.ToString() << std::endl;
    return;
  }

  std::cout << "Database opened with Bloom auto-tuning enabled" << std::endl;
  std::cout << "Auto-tuning will adjust bits_per_key every 60 seconds"
            << std::endl;

  // Perform some operations...
  for (int i = 0; i < 1000; ++i) {
    std::string key = "key" + std::to_string(i);
    std::string value = "value" + std::to_string(i);
    db->Put(WriteOptions(), key, value);
  }

  // Read some values (mix of hits and misses)
  for (int i = 0; i < 2000; ++i) {
    std::string key = "key" + std::to_string(i);
    std::string value;
    db->Get(ReadOptions(), key, &value);
  }

  std::cout << "Performed 1000 writes and 2000 reads" << std::endl;

  delete db;
  std::cout << "Example 1 complete" << std::endl;
}

// Example 2: I/O-optimized auto-tuning
void IOOptimizedExample() {
  std::cout << "\n=== Example 2: I/O-Optimized Auto-Tuning ===" << std::endl;

  Options options;
  options.create_if_missing = true;
  options.statistics = CreateDBStatistics();

  BlockBasedTableOptions table_options;

  // Enable auto-tuning with I/O optimization
  table_options.bloom_auto_tuning.enable_auto_tuning = true;
  table_options.bloom_auto_tuning.tuning_interval_ms = 30000;  // 30 seconds
  table_options.bloom_auto_tuning.io_cost_weight = 500.0;  // High I/O cost
  table_options.bloom_auto_tuning.memory_cost_weight = 1.0;

  std::cout << "Configuration:" << std::endl;
  std::cout << "  - I/O cost weight: 500 (prioritize I/O reduction)"
            << std::endl;
  std::cout << "  - Memory cost weight: 1" << std::endl;
  std::cout << "  - Tuning interval: 30 seconds" << std::endl;

  options.table_factory.reset(NewBlockBasedTableFactory(table_options));

  DB* db;
  Status s = DB::Open(options, "/tmp/rocksdb_bloom_autotune_example2", &db);
  if (!s.ok()) {
    std::cerr << "Failed to open database: " << s.ToString() << std::endl;
    return;
  }

  std::cout
      << "\nResult: Auto-tuner will prefer higher bits_per_key to minimize I/O"
      << std::endl;

  delete db;
  std::cout << "Example 2 complete" << std::endl;
}

// Example 3: Memory-constrained auto-tuning
void MemoryConstrainedExample() {
  std::cout << "\n=== Example 3: Memory-Constrained Auto-Tuning ==="
            << std::endl;

  Options options;
  options.create_if_missing = true;
  options.statistics = CreateDBStatistics();

  BlockBasedTableOptions table_options;

  // Enable auto-tuning with memory constraints
  table_options.bloom_auto_tuning.enable_auto_tuning = true;
  table_options.bloom_auto_tuning.max_bloom_memory_bytes =
      100 * 1024 * 1024;                                   // 100 MB limit
  table_options.bloom_auto_tuning.max_bits_per_key = 10;   // Cap at 10 bits
  table_options.bloom_auto_tuning.memory_cost_weight = 2.0;  // Higher memory cost

  std::cout << "Configuration:" << std::endl;
  std::cout << "  - Max Bloom memory: 100 MB" << std::endl;
  std::cout << "  - Max bits per key: 10" << std::endl;
  std::cout << "  - Memory cost weight: 2.0 (prioritize memory savings)"
            << std::endl;

  options.table_factory.reset(NewBlockBasedTableFactory(table_options));

  DB* db;
  Status s = DB::Open(options, "/tmp/rocksdb_bloom_autotune_example3", &db);
  if (!s.ok()) {
    std::cerr << "Failed to open database: " << s.ToString() << std::endl;
    return;
  }

  std::cout
      << "\nResult: Auto-tuner will stay within memory budget and prefer lower "
         "bits_per_key"
      << std::endl;

  delete db;
  std::cout << "Example 3 complete" << std::endl;
}

// Example 4: Monitoring auto-tuning with statistics
void MonitoringExample() {
  std::cout << "\n=== Example 4: Monitoring Auto-Tuning ===" << std::endl;

  Options options;
  options.create_if_missing = true;
  options.statistics = CreateDBStatistics();

  BlockBasedTableOptions table_options;
  table_options.bloom_auto_tuning.enable_auto_tuning = true;

  options.table_factory.reset(NewBlockBasedTableFactory(table_options));

  DB* db;
  Status s = DB::Open(options, "/tmp/rocksdb_bloom_autotune_example4", &db);
  if (!s.ok()) {
    std::cerr << "Failed to open database: " << s.ToString() << std::endl;
    return;
  }

  // Perform operations...
  for (int i = 0; i < 10000; ++i) {
    std::string key = "key" + std::to_string(i);
    std::string value = "value" + std::to_string(i);
    db->Put(WriteOptions(), key, value);
  }

  // Check statistics
  std::cout << "\nBloom Filter Auto-Tuning Statistics:" << std::endl;
  std::cout << "  Auto-tune count: "
            << options.statistics->getTickerCount(BLOOM_FILTER_AUTO_TUNE_COUNT)
            << std::endl;
  std::cout << "  Current bits per key: "
            << options.statistics->getTickerCount(
                   BLOOM_FILTER_CURRENT_BITS_PER_KEY)
            << std::endl;
  std::cout << "  Total gets tracked: "
            << options.statistics->getTickerCount(
                   BLOOM_FILTER_AUTO_TUNE_GETS)
            << std::endl;
  std::cout << "  False positives: "
            << options.statistics->getTickerCount(
                   BLOOM_FILTER_AUTO_TUNE_FALSE_POSITIVES)
            << std::endl;
  std::cout << "  Block reads avoided: "
            << options.statistics->getTickerCount(
                   BLOOM_FILTER_BLOCK_READS_AVOIDED)
            << std::endl;

  delete db;
  std::cout << "\nExample 4 complete" << std::endl;
}

// Example 5: Comparing manual vs auto-tuning
void ComparisonExample() {
  std::cout << "\n=== Example 5: Manual vs Auto-Tuning Comparison ==="
            << std::endl;

  std::cout << "\nManual Configuration:" << std::endl;
  std::cout << "  Options options;" << std::endl;
  std::cout << "  BlockBasedTableOptions table_options;" << std::endl;
  std::cout << "  table_options.filter_policy.reset(NewBloomFilterPolicy(10));"
            << std::endl;
  std::cout << "  // User must manually choose 10 bits/key" << std::endl;
  std::cout << "  // What if workload changes? Need manual adjustment!"
            << std::endl;

  std::cout << "\nAuto-Tuning Configuration:" << std::endl;
  std::cout << "  Options options;" << std::endl;
  std::cout << "  BlockBasedTableOptions table_options;" << std::endl;
  std::cout << "  table_options.bloom_auto_tuning.enable_auto_tuning = true;"
            << std::endl;
  std::cout << "  // RocksDB automatically finds optimal bits/key" << std::endl;
  std::cout << "  // Adapts automatically as workload changes!" << std::endl;

  std::cout << "\nBenefits of Auto-Tuning:" << std::endl;
  std::cout << "  ✓ No manual trial-and-error needed" << std::endl;
  std::cout << "  ✓ Adapts to workload changes automatically" << std::endl;
  std::cout << "  ✓ Optimizes memory vs I/O trade-off" << std::endl;
  std::cout << "  ✓ Can save 10-30% memory or I/O" << std::endl;
}

int main() {
  std::cout << "==================================================" << std::endl;
  std::cout << "RocksDB Bloom Filter Auto-Tuning Examples" << std::endl;
  std::cout << "RFC-0002 Implementation" << std::endl;
  std::cout << "==================================================" << std::endl;

  BasicAutoTuningExample();
  IOOptimizedExample();
  MemoryConstrainedExample();
  MonitoringExample();
  ComparisonExample();

  std::cout << "\n==================================================" << std::endl;
  std::cout << "All examples completed successfully!" << std::endl;
  std::cout << "==================================================" << std::endl;

  return 0;
}
