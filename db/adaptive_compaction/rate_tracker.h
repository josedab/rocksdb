//  Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).
//
// RateTracker - Tracks rates (e.g., writes/sec, bytes/sec) using a rolling
// window approach for adaptive compaction prediction.

#pragma once

#include <cstdint>
#include <deque>

#include "rocksdb/system_clock.h"

namespace ROCKSDB_NAMESPACE {

// RateTracker tracks the rate of events (e.g., write operations, bytes written)
// over a configurable time window using a rolling average approach.
class RateTracker {
 public:
  explicit RateTracker(SystemClock* clock, uint64_t window_micros = 60000000);

  // Record an event with the given value (e.g., bytes written)
  void Record(uint64_t value);

  // Get the current rate (events per second)
  double GetRate() const;

  // Get the trend over the window (positive = increasing, negative = decreasing)
  double GetTrend() const;

  // Reset the tracker
  void Reset();

 private:
  struct Sample {
    uint64_t timestamp_micros;
    uint64_t value;
  };

  void PruneOldSamples();

  SystemClock* clock_;
  uint64_t window_micros_;
  std::deque<Sample> samples_;
  uint64_t total_value_;
};

}  // namespace ROCKSDB_NAMESPACE
