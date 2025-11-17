//  Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).
//
// WorkloadMonitor - Monitors database workload metrics for adaptive compaction

#pragma once

#include <memory>

#include "db/adaptive_compaction/rate_tracker.h"
#include "rocksdb/system_clock.h"

namespace ROCKSDB_NAMESPACE {

class VersionSet;
class ColumnFamilyData;

// WorkloadMonitor tracks various database metrics to predict write stalls
class WorkloadMonitor {
 public:
  struct Metrics {
    // Write rate (rolling average)
    double write_ops_per_sec = 0.0;
    double write_mb_per_sec = 0.0;

    // L0 state
    int l0_file_count = 0;
    double l0_growth_rate = 0.0;  // files/sec

    // Compaction state
    double compaction_mb_per_sec = 0.0;
    int active_compactions = 0;

    // MemTable state
    int num_immutable_memtables = 0;
    double memtable_flush_rate = 0.0;  // flushes/sec

    // Trends
    double write_rate_trend = 0.0;  // Increasing/decreasing?
    double l0_growth_trend = 0.0;
  };

  explicit WorkloadMonitor(SystemClock* clock);

  // Record events
  void RecordWrite(size_t bytes);
  void RecordFlush();
  void RecordCompaction(size_t bytes_compacted);

  // Update L0 file count (called periodically)
  void UpdateL0FileCount(int count);

  // Get current metrics
  Metrics GetMetrics() const;

  // Reset all trackers
  void Reset();

 private:
  SystemClock* clock_;

  // Rate trackers
  RateTracker write_rate_tracker_;
  RateTracker write_bytes_tracker_;
  RateTracker compaction_tracker_;
  RateTracker flush_tracker_;

  // L0 tracking
  int current_l0_file_count_;
  uint64_t last_l0_update_time_;
  int last_l0_file_count_;

  // Helper to calculate L0 growth rate
  double CalculateL0GrowthRate() const;
};

}  // namespace ROCKSDB_NAMESPACE
