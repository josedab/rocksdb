//  Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).
//
// Example demonstrating how to use Adaptive Compaction in RocksDB

#include <iostream>

#include "rocksdb/db.h"
#include "rocksdb/options.h"

using namespace ROCKSDB_NAMESPACE;

// Example 1: Basic adaptive compaction
void BasicAdaptiveCompaction() {
  std::cout << "=== Example 1: Basic Adaptive Compaction ===" << std::endl;

  Options options;
  // Enable adaptive compaction with default settings
  options.adaptive_compaction.enable_adaptive_compaction = true;
  options.adaptive_compaction.predictor_type =
      AdaptiveCompactionOptions::PredictorType::kLinear;

  // Create database directory
  options.create_if_missing = true;

  DB* db;
  Status s = DB::Open(options, "/tmp/rocksdb_adaptive_basic", &db);
  if (!s.ok()) {
    std::cerr << "Error opening database: " << s.ToString() << std::endl;
    return;
  }

  std::cout << "Database opened with adaptive compaction enabled" << std::endl;
  std::cout << "- Predictor: Linear extrapolation" << std::endl;
  std::cout << "- Proactive margin: " << options.adaptive_compaction.proactive_margin_sec << "s" << std::endl;
  std::cout << "- Emergency margin: " << options.adaptive_compaction.emergency_margin_sec << "s" << std::endl;

  // Write some data
  for (int i = 0; i < 10000; i++) {
    std::string key = "key" + std::to_string(i);
    std::string value = "value" + std::to_string(i);
    s = db->Put(WriteOptions(), key, value);
    if (!s.ok()) {
      std::cerr << "Error writing: " << s.ToString() << std::endl;
      break;
    }
  }

  std::cout << "Wrote 10000 key-value pairs" << std::endl;
  std::cout << "Adaptive compaction will monitor and prevent write stalls" << std::endl;

  delete db;
}

// Example 2: Aggressive stall prevention for low-latency applications
void AggressiveStallPrevention() {
  std::cout << "\n=== Example 2: Aggressive Stall Prevention ===" << std::endl;

  Options options;
  options.create_if_missing = true;

  // Configure for low-latency application
  options.adaptive_compaction.enable_adaptive_compaction = true;

  // Start compaction earlier (60 seconds before predicted stall)
  options.adaptive_compaction.proactive_margin_sec = 60.0;

  // Emergency trigger earlier (15 seconds before stall)
  options.adaptive_compaction.emergency_margin_sec = 15.0;

  // Apply gradual slowdown earlier (90 seconds before stall)
  options.adaptive_compaction.soft_limit_margin_sec = 90.0;

  // Lower maximum write delay for better latency
  options.adaptive_compaction.max_write_delay_micros = 50;

  std::cout << "Configuration:" << std::endl;
  std::cout << "- Proactive margin: " << options.adaptive_compaction.proactive_margin_sec << "s" << std::endl;
  std::cout << "- Emergency margin: " << options.adaptive_compaction.emergency_margin_sec << "s" << std::endl;
  std::cout << "- Soft limit margin: " << options.adaptive_compaction.soft_limit_margin_sec << "s" << std::endl;
  std::cout << "- Max write delay: " << options.adaptive_compaction.max_write_delay_micros << "μs" << std::endl;

  DB* db;
  Status s = DB::Open(options, "/tmp/rocksdb_adaptive_aggressive", &db);
  if (!s.ok()) {
    std::cerr << "Error opening database: " << s.ToString() << std::endl;
    return;
  }

  std::cout << "This configuration minimizes write stall probability" << std::endl;
  std::cout << "Suitable for latency-sensitive applications" << std::endl;

  delete db;
}

// Example 3: Tuned for specific workload
void WorkloadTunedConfiguration() {
  std::cout << "\n=== Example 3: Workload-Tuned Configuration ===" << std::endl;

  Options options;
  options.create_if_missing = true;

  // Enable adaptive compaction
  options.adaptive_compaction.enable_adaptive_compaction = true;

  // Configure based on workload characteristics
  // Example: Large SST files (128MB instead of default 64MB)
  options.adaptive_compaction.avg_sst_size_mb = 128;
  options.target_file_size_base = 128 * 1024 * 1024;

  // Adjust compaction triggers
  options.level0_slowdown_writes_trigger = 30;
  options.level0_stop_writes_trigger = 48;

  // More frequent monitoring for high-write workloads
  options.adaptive_compaction.monitoring_interval_ms = 500;  // Check every 500ms

  std::cout << "Configuration for high-throughput workload:" << std::endl;
  std::cout << "- Average SST size: " << options.adaptive_compaction.avg_sst_size_mb << "MB" << std::endl;
  std::cout << "- L0 stop trigger: " << options.level0_stop_writes_trigger << std::endl;
  std::cout << "- Monitoring interval: " << options.adaptive_compaction.monitoring_interval_ms << "ms" << std::endl;

  DB* db;
  Status s = DB::Open(options, "/tmp/rocksdb_adaptive_tuned", &db);
  if (!s.ok()) {
    std::cerr << "Error opening database: " << s.ToString() << std::endl;
    return;
  }

  std::cout << "Prediction will be more accurate with workload-specific tuning" << std::endl;

  delete db;
}

// Example 4: Gradual slowdown disabled
void NoGradualSlowdown() {
  std::cout << "\n=== Example 4: Adaptive Compaction Without Gradual Slowdown ===" << std::endl;

  Options options;
  options.create_if_missing = true;

  // Enable adaptive compaction but disable gradual slowdown
  options.adaptive_compaction.enable_adaptive_compaction = true;
  options.adaptive_compaction.enable_gradual_slowdown = false;

  std::cout << "Configuration:" << std::endl;
  std::cout << "- Adaptive compaction: enabled" << std::endl;
  std::cout << "- Gradual slowdown: disabled" << std::endl;

  DB* db;
  Status s = DB::Open(options, "/tmp/rocksdb_adaptive_no_slowdown", &db);
  if (!s.ok()) {
    std::cerr << "Error opening database: " << s.ToString() << std::endl;
    return;
  }

  std::cout << "This configuration uses proactive compaction only" << std::endl;
  std::cout << "No write slowdown applied (falls back to RocksDB defaults)" << std::endl;

  delete db;
}

int main() {
  std::cout << "RocksDB Adaptive Compaction Examples" << std::endl;
  std::cout << "=====================================" << std::endl;
  std::cout << std::endl;

  // Run all examples
  BasicAdaptiveCompaction();
  AggressiveStallPrevention();
  WorkloadTunedConfiguration();
  NoGradualSlowdown();

  std::cout << "\n=====================================" << std::endl;
  std::cout << "All examples completed successfully!" << std::endl;
  std::cout << "Check /tmp/rocksdb_adaptive_* directories for the databases" << std::endl;

  return 0;
}
