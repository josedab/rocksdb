//  Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).
//
// StallPredictor - Predicts time until write stall occurs

#pragma once

#include <limits>

#include "db/adaptive_compaction/workload_monitor.h"

namespace ROCKSDB_NAMESPACE {

// Abstract base class for stall prediction
class StallPredictor {
 public:
  virtual ~StallPredictor() = default;

  // Predict time until write stall (in seconds)
  // Returns infinity if no stall is predicted
  virtual double PredictTimeToStall(const WorkloadMonitor::Metrics& metrics) = 0;

  // Check if prediction model has encountered an error
  virtual bool HasError() const { return false; }
};

// Simple linear extrapolation predictor
class SimpleStallPredictor : public StallPredictor {
 public:
  SimpleStallPredictor(int stop_writes_trigger, uint64_t memtable_size_mb,
                       uint64_t avg_sst_size_mb);

  double PredictTimeToStall(
      const WorkloadMonitor::Metrics& metrics) override;

 private:
  int stop_writes_trigger_;
  uint64_t memtable_size_mb_;
  uint64_t avg_sst_size_mb_;
};

}  // namespace ROCKSDB_NAMESPACE
