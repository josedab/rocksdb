//  Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).
//
// GradualWriteController - Implements gradual write slowdown based on
// predicted time to stall

#pragma once

#include <cstdint>

#include "rocksdb/advanced_options.h"
#include "rocksdb/env.h"

namespace ROCKSDB_NAMESPACE {

// GradualWriteController implements gradual backpressure on writes
// to prevent hard stalls. Unlike the binary slow/stop approach,
// this provides a smooth degradation curve.
class GradualWriteController {
 public:
  explicit GradualWriteController(const AdaptiveCompactionOptions& options);

  // Calculate write delay in microseconds based on predicted time to stall
  // Returns 0 if no delay needed
  uint64_t CalculateWriteDelayMicros(double time_to_stall_sec) const;

  // Apply write delay (sleep)
  void ApplyWriteDelay(Env* env, uint64_t delay_micros) const;

 private:
  AdaptiveCompactionOptions options_;
};

}  // namespace ROCKSDB_NAMESPACE
