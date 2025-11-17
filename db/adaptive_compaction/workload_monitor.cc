//  Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).

#include "db/adaptive_compaction/workload_monitor.h"

#include <algorithm>

namespace ROCKSDB_NAMESPACE {

WorkloadMonitor::WorkloadMonitor(SystemClock* clock)
    : clock_(clock),
      write_rate_tracker_(clock, 60000000),      // 60 second window
      write_bytes_tracker_(clock, 60000000),     // 60 second window
      compaction_tracker_(clock, 60000000),      // 60 second window
      flush_tracker_(clock, 60000000),           // 60 second window
      current_l0_file_count_(0),
      last_l0_update_time_(0),
      last_l0_file_count_(0) {}

void WorkloadMonitor::RecordWrite(size_t bytes) {
  write_rate_tracker_.Record(1);  // One operation
  write_bytes_tracker_.Record(bytes);
}

void WorkloadMonitor::RecordFlush() {
  flush_tracker_.Record(1);
}

void WorkloadMonitor::RecordCompaction(size_t bytes_compacted) {
  compaction_tracker_.Record(bytes_compacted);
}

void WorkloadMonitor::UpdateL0FileCount(int count) {
  last_l0_file_count_ = current_l0_file_count_;
  current_l0_file_count_ = count;
  last_l0_update_time_ = clock_->NowMicros();
}

WorkloadMonitor::Metrics WorkloadMonitor::GetMetrics() const {
  Metrics metrics;

  metrics.write_ops_per_sec = write_rate_tracker_.GetRate();
  metrics.write_mb_per_sec =
      write_bytes_tracker_.GetRate() / (1024.0 * 1024.0);

  metrics.l0_file_count = current_l0_file_count_;
  metrics.l0_growth_rate = CalculateL0GrowthRate();

  metrics.compaction_mb_per_sec =
      compaction_tracker_.GetRate() / (1024.0 * 1024.0);

  metrics.memtable_flush_rate = flush_tracker_.GetRate();

  // Get trends
  metrics.write_rate_trend = write_bytes_tracker_.GetTrend();
  metrics.l0_growth_trend = metrics.l0_growth_rate;

  return metrics;
}

void WorkloadMonitor::Reset() {
  write_rate_tracker_.Reset();
  write_bytes_tracker_.Reset();
  compaction_tracker_.Reset();
  flush_tracker_.Reset();
  current_l0_file_count_ = 0;
  last_l0_update_time_ = 0;
  last_l0_file_count_ = 0;
}

double WorkloadMonitor::CalculateL0GrowthRate() const {
  if (last_l0_update_time_ == 0) {
    return 0.0;
  }

  uint64_t now = clock_->NowMicros();
  uint64_t time_diff = now - last_l0_update_time_;

  if (time_diff == 0) {
    return 0.0;
  }

  int file_diff = current_l0_file_count_ - last_l0_file_count_;

  // Convert to files per second
  return (file_diff * 1000000.0) / time_diff;
}

}  // namespace ROCKSDB_NAMESPACE
