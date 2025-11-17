// Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).
//
// Example demonstrating the Compaction Cost Estimator API
// This example shows how to use the API to predict compaction costs
// before executing compactions for better capacity planning.

#include <iostream>
#include <string>

#include "rocksdb/db.h"
#include "rocksdb/options.h"

using namespace ROCKSDB_NAMESPACE;

std::string kDBPath = "/tmp/rocksdb_compaction_estimator_example";

int main() {
  DB* db;
  Options options;

  // Optimize RocksDB for this example
  options.create_if_missing = true;
  options.max_background_jobs = 4;

  // Configure LSM tree parameters
  options.write_buffer_size = 64 * 1024 * 1024;  // 64MB
  options.max_bytes_for_level_base = 256 * 1024 * 1024;  // 256MB
  options.max_bytes_for_level_multiplier = 10;
  options.level0_file_num_compaction_trigger = 4;

  // Disable auto compaction for demonstration
  options.disable_auto_compactions = true;

  // Open database
  Status s = DB::Open(options, kDBPath, &db);
  if (!s.ok()) {
    std::cerr << "Unable to open database: " << s.ToString() << std::endl;
    return 1;
  }

  std::cout << "=== Compaction Cost Estimator Example ===" << std::endl;
  std::cout << std::endl;

  // Write some data to create SST files
  std::cout << "Writing data to database..." << std::endl;
  WriteOptions write_options;
  for (int i = 0; i < 10; ++i) {
    for (int j = 0; j < 1000; ++j) {
      std::string key = "key_" + std::to_string(i * 1000 + j);
      std::string value(1000, 'a' + (i % 26));
      s = db->Put(write_options, key, value);
      if (!s.ok()) {
        std::cerr << "Put failed: " << s.ToString() << std::endl;
        delete db;
        return 1;
      }
    }

    // Flush to create SST files
    FlushOptions flush_options;
    s = db->Flush(flush_options);
    if (!s.ok()) {
      std::cerr << "Flush failed: " << s.ToString() << std::endl;
      delete db;
      return 1;
    }
  }
  std::cout << "Data written successfully!" << std::endl;
  std::cout << std::endl;

  // Example 1: Estimate cost of compacting a specific level
  std::cout << "--- Example 1: Estimate Level Compaction Cost ---" << std::endl;
  CompactionEstimate estimate =
      db->EstimateCompactionCost(db->DefaultColumnFamily(), 0);

  std::cout << "Compacting L0 to L1 will:" << std::endl;
  std::cout << "  - Read:  " << estimate.input_bytes / 1024 / 1024 << " MB"
            << std::endl;
  std::cout << "  - Write: " << estimate.output_bytes / 1024 / 1024 << " MB"
            << std::endl;
  std::cout << "  - Total I/O: " << estimate.estimated_io_bytes / 1024 / 1024
            << " MB" << std::endl;
  std::cout << "  - Estimated time: " << estimate.estimated_time_sec
            << " seconds" << std::endl;
  std::cout << "  - Write amplification: "
            << estimate.write_amplification_factor << "x" << std::endl;
  std::cout << std::endl;

  // Using the ToString() method for convenience
  std::cout << "Quick summary: " << estimate.ToString() << std::endl;
  std::cout << std::endl;

  // Example 2: Make decision based on estimate
  std::cout << "--- Example 2: Conditional Compaction ---" << std::endl;
  const double MAX_ACCEPTABLE_TIME = 300.0;  // 5 minutes

  if (estimate.estimated_time_sec > MAX_ACCEPTABLE_TIME) {
    std::cout << "Compaction estimated to take "
              << estimate.estimated_time_sec
              << "s (> " << MAX_ACCEPTABLE_TIME << "s threshold)"
              << std::endl;
    std::cout << "Deferring compaction to off-peak hours..." << std::endl;
  } else {
    std::cout << "Compaction estimated to take "
              << estimate.estimated_time_sec
              << "s (< " << MAX_ACCEPTABLE_TIME << "s threshold)"
              << std::endl;
    std::cout << "Proceeding with compaction..." << std::endl;

    CompactRangeOptions compact_options;
    s = db->CompactRange(compact_options, nullptr, nullptr);
    if (!s.ok()) {
      std::cerr << "CompactRange failed: " << s.ToString() << std::endl;
    } else {
      std::cout << "Compaction completed successfully!" << std::endl;
    }
  }
  std::cout << std::endl;

  // Example 3: Estimate manual compaction for a specific range
  std::cout << "--- Example 3: Estimate Manual Compaction for Range ---"
            << std::endl;

  std::string begin_key = "key_2000";
  std::string end_key = "key_5000";
  Slice begin(begin_key);
  Slice end(end_key);

  CompactRangeOptions cro;
  CompactionEstimate range_estimate =
      db->EstimateManualCompactionCost(cro, db->DefaultColumnFamily(),
                                        &begin, &end);

  std::cout << "Compacting range [" << begin_key << ", " << end_key
            << "]:" << std::endl;
  std::cout << range_estimate.ToString() << std::endl;
  std::cout << std::endl;

  // Example 4: Estimate overall Write Amplification Factor
  std::cout << "--- Example 4: Overall Write Amplification Factor ---"
            << std::endl;

  double waf = db->EstimateWriteAmplificationFactor(db->DefaultColumnFamily());

  std::cout << "Estimated WAF for current configuration: " << waf << "x"
            << std::endl;
  std::cout << "This means for every 1GB written by users, approximately "
            << waf << "GB will be written to disk" << std::endl;
  std::cout << std::endl;

  // Example 5: Capacity Planning
  std::cout << "--- Example 5: Capacity Planning ---" << std::endl;

  const uint64_t USER_WRITES_PER_DAY_GB = 100;
  uint64_t actual_disk_writes_gb =
      static_cast<uint64_t>(USER_WRITES_PER_DAY_GB * waf);

  std::cout << "With " << USER_WRITES_PER_DAY_GB
            << "GB of user writes per day:" << std::endl;
  std::cout << "  - Actual disk writes: " << actual_disk_writes_gb
            << "GB/day" << std::endl;
  std::cout << "  - Monthly disk writes: " << actual_disk_writes_gb * 30
            << "GB/month" << std::endl;
  std::cout << std::endl;

  // Example 6: Compare different compaction strategies
  std::cout << "--- Example 6: Configuration Comparison ---" << std::endl;

  std::cout << "Testing different level multipliers:" << std::endl;
  for (int multiplier = 5; multiplier <= 15; multiplier += 5) {
    Options test_options = options;
    test_options.max_bytes_for_level_multiplier = multiplier;

    std::cout << "  Multiplier " << multiplier << ": WAF ≈ "
              << (1.0 + multiplier * 0.5) << "x (theoretical)" << std::endl;
  }
  std::cout << "Note: Actual WAF depends on data patterns and workload"
            << std::endl;
  std::cout << std::endl;

  // Cleanup
  delete db;

  std::cout << "=== Example Complete ===" << std::endl;
  std::cout << std::endl;
  std::cout << "Key Takeaways:" << std::endl;
  std::cout << "1. EstimateCompactionCost() helps predict level compaction costs"
            << std::endl;
  std::cout << "2. EstimateManualCompactionCost() estimates range compactions"
            << std::endl;
  std::cout << "3. EstimateWriteAmplificationFactor() aids capacity planning"
            << std::endl;
  std::cout << "4. Use estimates to schedule compactions intelligently"
            << std::endl;
  std::cout << "5. Estimates help compare different LSM configurations"
            << std::endl;

  return 0;
}
