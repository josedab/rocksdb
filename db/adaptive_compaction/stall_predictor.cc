//  Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).

#include "db/adaptive_compaction/stall_predictor.h"

#include <algorithm>
#include <cmath>

namespace ROCKSDB_NAMESPACE {

SimpleStallPredictor::SimpleStallPredictor(int stop_writes_trigger,
                                           uint64_t memtable_size_mb,
                                           uint64_t avg_sst_size_mb)
    : stop_writes_trigger_(stop_writes_trigger),
      memtable_size_mb_(memtable_size_mb),
      avg_sst_size_mb_(avg_sst_size_mb) {}

double SimpleStallPredictor::PredictTimeToStall(
    const WorkloadMonitor::Metrics& metrics) {
  // How many more L0 files until stall?
  int files_until_stall = stop_writes_trigger_ - metrics.l0_file_count;

  if (files_until_stall <= 0) {
    return 0.0;  // Already at stall threshold
  }

  // Estimate L0 flush rate (new files created from MemTable flushes)
  // Flush rate is in flushes/sec, which corresponds to new L0 files
  double l0_flush_rate = 0.0;
  if (memtable_size_mb_ > 0 && metrics.write_mb_per_sec > 0) {
    l0_flush_rate = metrics.write_mb_per_sec / memtable_size_mb_;
  }

  // Estimate L0 compaction rate (files removed by compaction)
  // Compaction rate is in MB/sec, convert to files/sec
  double l0_compact_rate = 0.0;
  if (avg_sst_size_mb_ > 0 && metrics.compaction_mb_per_sec > 0) {
    l0_compact_rate = metrics.compaction_mb_per_sec / avg_sst_size_mb_;
  }

  // Net L0 growth rate = flush rate - compaction rate
  double net_l0_growth = l0_flush_rate - l0_compact_rate;

  if (net_l0_growth <= 0) {
    // Compaction is keeping up or ahead
    return std::numeric_limits<double>::max();
  }

  // Time until stall = files_until_stall / net_growth_rate
  double time_to_stall = files_until_stall / net_l0_growth;

  // Cap at a reasonable maximum (e.g., 10 minutes = 600 seconds)
  return std::min(time_to_stall, 600.0);
}

}  // namespace ROCKSDB_NAMESPACE
