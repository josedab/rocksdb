//  Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).

#include "db/adaptive_compaction/rate_tracker.h"

#include <algorithm>
#include <cmath>

namespace ROCKSDB_NAMESPACE {

RateTracker::RateTracker(SystemClock* clock, uint64_t window_micros)
    : clock_(clock), window_micros_(window_micros), total_value_(0) {
  assert(clock_ != nullptr);
}

void RateTracker::Record(uint64_t value) {
  uint64_t now = clock_->NowMicros();
  samples_.push_back({now, value});
  total_value_ += value;
  PruneOldSamples();
}

double RateTracker::GetRate() const {
  if (samples_.empty()) {
    return 0.0;
  }

  // Remove old samples from consideration without modifying the deque
  uint64_t now = clock_->NowMicros();
  uint64_t cutoff_time = now - window_micros_;

  uint64_t sum = 0;
  uint64_t earliest_time = now;

  for (const auto& sample : samples_) {
    if (sample.timestamp_micros >= cutoff_time) {
      sum += sample.value;
      earliest_time = std::min(earliest_time, sample.timestamp_micros);
    }
  }

  uint64_t time_range = now - earliest_time;
  if (time_range == 0) {
    return 0.0;
  }

  // Convert to per-second rate
  return (sum * 1000000.0) / time_range;
}

double RateTracker::GetTrend() const {
  if (samples_.size() < 2) {
    return 0.0;
  }

  uint64_t now = clock_->NowMicros();
  uint64_t cutoff_time = now - window_micros_;

  // Split the window in half
  uint64_t mid_time = cutoff_time + (window_micros_ / 2);

  uint64_t first_half_sum = 0;
  uint64_t second_half_sum = 0;
  uint64_t first_half_count = 0;
  uint64_t second_half_count = 0;

  for (const auto& sample : samples_) {
    if (sample.timestamp_micros >= cutoff_time) {
      if (sample.timestamp_micros < mid_time) {
        first_half_sum += sample.value;
        first_half_count++;
      } else {
        second_half_sum += sample.value;
        second_half_count++;
      }
    }
  }

  if (first_half_count == 0 || second_half_count == 0) {
    return 0.0;
  }

  double first_half_avg = static_cast<double>(first_half_sum) / first_half_count;
  double second_half_avg = static_cast<double>(second_half_sum) / second_half_count;

  // Return the difference (positive = increasing, negative = decreasing)
  return second_half_avg - first_half_avg;
}

void RateTracker::Reset() {
  samples_.clear();
  total_value_ = 0;
}

void RateTracker::PruneOldSamples() {
  uint64_t now = clock_->NowMicros();
  uint64_t cutoff_time = now - window_micros_;

  while (!samples_.empty() && samples_.front().timestamp_micros < cutoff_time) {
    total_value_ -= samples_.front().value;
    samples_.pop_front();
  }
}

}  // namespace ROCKSDB_NAMESPACE
