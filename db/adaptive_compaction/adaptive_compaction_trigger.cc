//  Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).

#include "db/adaptive_compaction/adaptive_compaction_trigger.h"

#include "logging/logging.h"

namespace ROCKSDB_NAMESPACE {

AdaptiveCompactionTrigger::AdaptiveCompactionTrigger(
    const AdaptiveCompactionOptions& options,
    std::unique_ptr<StallPredictor> predictor)
    : options_(options),
      predictor_(std::move(predictor)),
      last_predicted_time_to_stall_(0.0) {}

AdaptiveCompactionTrigger::Action AdaptiveCompactionTrigger::DecideAction(
    const WorkloadMonitor::Metrics& metrics) {
  if (!predictor_) {
    return Action::kNone;
  }

  double time_to_stall = predictor_->PredictTimeToStall(metrics);
  last_predicted_time_to_stall_ = time_to_stall;

  // Emergency: approaching stall very soon
  if (time_to_stall < options_.emergency_margin_sec) {
    ROCKS_LOG_WARN(nullptr,
                   "Emergency compaction triggered: stall predicted in %.2f seconds",
                   time_to_stall);
    return Action::kEmergency;
  }

  // Proactive: stall predicted within proactive margin
  if (time_to_stall < options_.proactive_margin_sec) {
    ROCKS_LOG_INFO(nullptr,
                   "Triggering compaction: stall predicted in %.2f seconds",
                   time_to_stall);
    return Action::kTriggerCompaction;
  }

  // Soft limit: stall predicted within soft limit margin
  if (time_to_stall < options_.soft_limit_margin_sec) {
    ROCKS_LOG_INFO(nullptr,
                   "Applying soft write limit: stall predicted in %.2f seconds",
                   time_to_stall);
    return Action::kSoftLimit;
  }

  return Action::kNone;  // All good
}

bool AdaptiveCompactionTrigger::ShouldFallbackToStatic() const {
  return predictor_ && predictor_->HasError();
}

}  // namespace ROCKSDB_NAMESPACE
