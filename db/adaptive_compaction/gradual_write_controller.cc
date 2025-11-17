//  Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).

#include "db/adaptive_compaction/gradual_write_controller.h"

#include <algorithm>

namespace ROCKSDB_NAMESPACE {

GradualWriteController::GradualWriteController(
    const AdaptiveCompactionOptions& options)
    : options_(options) {}

uint64_t GradualWriteController::CalculateWriteDelayMicros(
    double time_to_stall_sec) const {
  if (!options_.enable_gradual_slowdown) {
    return 0;
  }

  if (time_to_stall_sec > options_.soft_limit_margin_sec) {
    return 0;  // No delay needed
  }

  // Linear slowdown: more delay as we approach stall
  // time_to_stall=soft_limit_margin → 0μs delay
  // time_to_stall=0 → max_write_delay_micros
  double delay_factor =
      (options_.soft_limit_margin_sec - time_to_stall_sec) /
      options_.soft_limit_margin_sec;

  // Ensure factor is in [0, 1]
  delay_factor = std::max(0.0, std::min(1.0, delay_factor));

  uint64_t delay = static_cast<uint64_t>(delay_factor *
                                         options_.max_write_delay_micros);

  return delay;
}

void GradualWriteController::ApplyWriteDelay(Env* env,
                                              uint64_t delay_micros) const {
  if (delay_micros > 0 && env) {
    env->SleepForMicroseconds(static_cast<int>(delay_micros));
  }
}

}  // namespace ROCKSDB_NAMESPACE
