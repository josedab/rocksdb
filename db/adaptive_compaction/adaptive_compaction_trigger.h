//  Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).
//
// AdaptiveCompactionTrigger - Decides when to trigger compaction based on
// predicted write stalls

#pragma once

#include <memory>

#include "db/adaptive_compaction/stall_predictor.h"
#include "db/adaptive_compaction/workload_monitor.h"
#include "rocksdb/advanced_options.h"

namespace ROCKSDB_NAMESPACE {

class WriteController;

// AdaptiveCompactionTrigger uses stall predictions to decide when to
// proactively trigger compaction and adjust write rates
class AdaptiveCompactionTrigger {
 public:
  enum class Action {
    kNone,               // No action needed
    kSoftLimit,          // Gradual write slowdown
    kTriggerCompaction,  // Start compaction now
    kEmergency           // Max compaction threads + hard throttle
  };

  AdaptiveCompactionTrigger(const AdaptiveCompactionOptions& options,
                            std::unique_ptr<StallPredictor> predictor);

  // Decide what action to take based on current metrics
  Action DecideAction(const WorkloadMonitor::Metrics& metrics);

  // Get the last predicted time to stall (for monitoring/debugging)
  double GetLastPredictedTimeToStall() const {
    return last_predicted_time_to_stall_;
  }

  // Check if adaptive compaction has encountered an error and should fallback
  bool ShouldFallbackToStatic() const;

 private:
  AdaptiveCompactionOptions options_;
  std::unique_ptr<StallPredictor> predictor_;
  double last_predicted_time_to_stall_;
};

}  // namespace ROCKSDB_NAMESPACE
