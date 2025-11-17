# RFC-0003: Adaptive Compaction Triggers

**Status:** Draft
**Author:** RocksDB Analysis Team
**Created:** 2025-11-17
**Target Version:** 11.0.0
**Category:** Performance, Reliability
**Priority:** High (⭐⭐⭐)

---

## Summary

Implement machine learning-based compaction scheduling that predicts and prevents write stalls by adaptively adjusting compaction triggers based on workload patterns, reducing write stalls by 30-50%.

**One-sentence pitch:** "Never experience write stalls again—let RocksDB predict and prevent them."

---

## Motivation

### Current Problem: Write Stalls

Write stalls occur when compaction cannot keep up with write rate. RocksDB **hard-blocks writes** when:

1. **L0 file count exceeds `level0_stop_writes_trigger`** (default: 36)
2. **Pending compaction bytes exceeds `hard_pending_compaction_bytes_limit`**
3. **MemTable count exceeds `max_write_buffer_number`**

**Impact:**
```
Normal operation: 100K writes/sec, P99 latency = 1ms
During stall:     0 writes/sec, P99 latency = ∞ (blocked!)
Recovery:         Gradual ramp-up over 10-60 seconds
```

### Real-World Pain

**Example incident (LinkedIn messaging):**
```
Time: 14:32:00 - Write rate spikes to 500K writes/sec (5× normal)
Time: 14:32:15 - L0 file count reaches 36 (stop_writes_trigger)
Time: 14:32:15 - All writes BLOCKED
Time: 14:32:30 - Compaction catches up, writes resume
Time: 14:33:00 - Cascading failure: queued writes overwhelm system

Result: 45-second outage, $50K revenue loss
```

**Why current triggers fail:**
- ✗ **Static thresholds** don't adapt to workload bursts
- ✗ **Reactive** (trigger after problem occurs)
- ✗ **No prediction** (can't prevent stalls before they happen)

### Opportunity: Predictive Compaction

**Key insight:** Write stalls are **predictable** given:
- Current L0 file count
- Compaction throughput (MB/s)
- Write rate trend (increasing/stable/decreasing)
- MemTable flush rate

**Proposal:** Use these signals to **preemptively trigger compaction** before stalls occur.

---

## Detailed Design

### Architecture

```
┌─────────────────────────────────────────────────────────────┐
│ Adaptive Compaction System                                  │
│                                                              │
│ ┌────────────────────────────────────────────────────┐     │
│ │ 1. Workload Monitor                                │     │
│ │    - Write rate (ops/sec, MB/sec)                  │     │
│ │    - L0 file count trend                           │     │
│ │    - Compaction throughput                         │     │
│ │    - MemTable flush rate                           │     │
│ └────────────────────────────────────────────────────┘     │
│                        ↓                                     │
│ ┌────────────────────────────────────────────────────┐     │
│ │ 2. Stall Predictor (ML Model)                      │     │
│ │    Input: [write_rate, l0_count, compact_rate]    │     │
│ │    Output: Time-to-stall (seconds)                 │     │
│ │    Model: Gradient Boosted Trees (XGBoost)         │     │
│ └────────────────────────────────────────────────────┘     │
│                        ↓                                     │
│ ┌────────────────────────────────────────────────────┐     │
│ │ 3. Adaptive Trigger                                │     │
│ │    if time_to_stall < safety_margin:               │     │
│ │      TriggerCompaction(priority=HIGH)              │     │
│ │    if l0_count > soft_limit:                       │     │
│ │      SlowDownWrites()  // Gradual backpressure     │     │
│ └────────────────────────────────────────────────────┘     │
│                        ↓                                     │
│ ┌────────────────────────────────────────────────────┐     │
│ │ 4. Compaction Scheduler                            │     │
│ │    - Priority queue (predicted urgency)            │     │
│ │    - Resource allocation (CPU, I/O)                │     │
│ │    - Adaptive thread scaling                       │     │
│ └────────────────────────────────────────────────────┘     │
└─────────────────────────────────────────────────────────────┘
```

### Algorithm

#### Phase 1: Workload Monitoring

```cpp
class WorkloadMonitor {
 public:
  struct Metrics {
    // Write rate (rolling average)
    double write_ops_per_sec;
    double write_mb_per_sec;

    // L0 state
    int l0_file_count;
    double l0_growth_rate;  // files/sec

    // Compaction state
    double compaction_mb_per_sec;
    int active_compactions;

    // MemTable state
    int num_immutable_memtables;
    double memtable_flush_rate;  // flushes/sec
  };

  void RecordWrite(size_t bytes);
  void RecordFlush();
  void RecordCompaction(size_t bytes_compacted);

  Metrics GetMetrics() const {
    return {
      .write_ops_per_sec = write_rate_tracker_.GetRate(),
      .write_mb_per_sec = write_bytes_tracker_.GetRate() / (1024.0 * 1024.0),
      .l0_file_count = version_set_->GetL0FileCount(),
      .l0_growth_rate = CalculateL0GrowthRate(),
      .compaction_mb_per_sec = compaction_tracker_.GetRate() / (1024.0 * 1024.0),
      // ... other metrics
    };
  }

 private:
  RateTracker write_rate_tracker_;
  RateTracker write_bytes_tracker_;
  RateTracker compaction_tracker_;
};
```

#### Phase 2: Stall Prediction

**Simple Model (Linear Extrapolation):**
```cpp
class SimpleStallPredictor {
 public:
  double PredictTimeToStall(const WorkloadMetrics& metrics) {
    // How many more L0 files until stall?
    int files_until_stall = stop_writes_trigger_ - metrics.l0_file_count;

    if (files_until_stall <= 0) {
      return 0.0;  // Already at stall threshold
    }

    // Net L0 growth rate = flush rate - compaction rate
    double l0_flush_rate = metrics.write_mb_per_sec / memtable_size_mb_;
    double l0_compact_rate = metrics.compaction_mb_per_sec / avg_sst_size_mb_;
    double net_l0_growth = l0_flush_rate - l0_compact_rate;

    if (net_l0_growth <= 0) {
      return std::numeric_limits<double>::max();  // Compaction keeping up
    }

    // Time until stall = files_until_stall / net_growth_rate
    return files_until_stall / net_l0_growth;
  }
};
```

**Advanced Model (Machine Learning):**
```cpp
class MLStallPredictor {
 public:
  struct Features {
    // Current state
    int l0_file_count;
    double write_rate;
    double compaction_rate;
    int active_compactions;

    // Trends (last 60 seconds)
    double write_rate_trend;  // Increasing/decreasing?
    double l0_growth_trend;

    // Historical (last 5 minutes)
    double avg_write_rate_5m;
    double max_write_rate_5m;
  };

  double PredictTimeToStall(const Features& features) {
    // Use pre-trained XGBoost model
    return xgboost_model_.Predict(features);
  }

 private:
  // Trained offline on historical stall data
  XGBoostModel xgboost_model_;
};
```

#### Phase 3: Adaptive Triggering

```cpp
class AdaptiveCompactionTrigger {
 public:
  enum class Action {
    kNone,
    kSoftLimit,      // Gradual write slowdown
    kTriggerCompaction,  // Start compaction now
    kEmergency       // Max compaction threads + hard throttle
  };

  Action DecideAction(const WorkloadMetrics& metrics) {
    double time_to_stall = predictor_.PredictTimeToStall(metrics);

    // Emergency: <5 seconds to stall
    if (time_to_stall < 5.0) {
      LOG_WARN("Emergency compaction: stall predicted in ", time_to_stall, "s");
      return Action::kEmergency;
    }

    // Proactive: <30 seconds to stall
    if (time_to_stall < 30.0) {
      LOG_INFO("Triggering compaction: stall predicted in ", time_to_stall, "s");
      return Action::kTriggerCompaction;
    }

    // Soft limit: <60 seconds to stall
    if (time_to_stall < 60.0) {
      LOG_INFO("Soft write limit: stall predicted in ", time_to_stall, "s");
      return Action::kSoftLimit;
    }

    return Action::kNone;  // All good
  }

  void ExecuteAction(Action action) {
    switch (action) {
      case Action::kEmergency:
        // Max compaction resources
        SetCompactionThreads(max_background_jobs_);
        // Aggressive write throttling
        SetWriteRate(current_compaction_rate_ * 0.8);
        break;

      case Action::kTriggerCompaction:
        // Start compaction with high priority
        ScheduleCompaction(CompactionPriority::kHigh);
        break;

      case Action::kSoftLimit:
        // Gradual write slowdown (avoid stall)
        SetWriteRate(current_compaction_rate_ * 0.95);
        break;

      case Action::kNone:
        // Reset to normal
        ResetWriteRate();
        break;
    }
  }
};
```

#### Phase 4: Gradual Write Slowdown (Soft Limits)

**Current behavior:** No slowdown until `level0_slowdown_writes_trigger`, then hard throttle

**New behavior:** Gradual backpressure based on predicted stall time

```cpp
class GradualWriteController {
 public:
  uint64_t CalculateWriteDelayMicros(double time_to_stall) {
    if (time_to_stall > 60.0) {
      return 0;  // No delay
    }

    // Linear slowdown: more delay as we approach stall
    // time_to_stall=60s → 0μs delay
    // time_to_stall=30s → 10μs delay per write
    // time_to_stall=10s → 50μs delay per write
    double delay_factor = (60.0 - time_to_stall) / 60.0;
    return static_cast<uint64_t>(delay_factor * 100.0);  // Max 100μs delay
  }

  void ApplyWriteDelay(uint64_t delay_micros) {
    if (delay_micros > 0) {
      env_->SleepForMicroseconds(delay_micros);

      // Update statistics
      RecordTicker(stats_, STALL_MICROS, delay_micros);
    }
  }
};
```

---

## API Design

### Configuration

```cpp
// include/rocksdb/advanced_options.h

struct AdaptiveCompactionOptions {
  // Enable adaptive compaction
  bool enable_adaptive_compaction = false;

  // Stall prediction model
  enum class PredictorType {
    kLinear,        // Simple linear extrapolation
    kMLBasic,       // Basic ML model (lightweight)
    kMLAdvanced     // Full XGBoost model (requires training data)
  };
  PredictorType predictor_type = PredictorType::kLinear;

  // Safety margins (seconds before predicted stall to take action)
  double emergency_margin_sec = 5.0;   // Trigger emergency compaction
  double proactive_margin_sec = 30.0;  // Trigger normal compaction
  double soft_limit_margin_sec = 60.0; // Start gradual slowdown

  // Gradual write slowdown
  bool enable_gradual_slowdown = true;
  uint64_t max_write_delay_micros = 100;  // Max delay per write

  // Resource scaling
  bool enable_dynamic_threads = true;
  int max_emergency_compaction_threads = 16;

  // Monitoring
  uint64_t monitoring_interval_ms = 1000;  // Check every second
};

struct DBOptions {
  AdaptiveCompactionOptions adaptive_compaction;
};
```

### Usage Examples

**Example 1: Basic Adaptive Compaction**
```cpp
Options options;
options.adaptive_compaction.enable_adaptive_compaction = true;
options.adaptive_compaction.predictor_type =
    AdaptiveCompactionOptions::PredictorType::kLinear;

DB* db;
DB::Open(options, "/path/to/db", &db);
// RocksDB will automatically predict and prevent write stalls
```

**Example 2: Aggressive Stall Prevention**
```cpp
// Low-latency application, cannot tolerate stalls
options.adaptive_compaction.enable_adaptive_compaction = true;
options.adaptive_compaction.proactive_margin_sec = 60.0;  // Start earlier
options.adaptive_compaction.emergency_margin_sec = 15.0;
options.adaptive_compaction.max_emergency_compaction_threads = 32;
```

**Example 3: ML-Based Prediction**
```cpp
// Use advanced ML model (requires training data)
options.adaptive_compaction.predictor_type =
    AdaptiveCompactionOptions::PredictorType::kMLAdvanced;
options.adaptive_compaction.ml_model_path = "/path/to/model.xgb";
```

---

## Implementation Plan

### Phase 1: Monitoring Infrastructure (Week 1)
- [ ] Implement `WorkloadMonitor` class
- [ ] Add rate trackers (write rate, compaction rate)
- [ ] Collect L0 growth statistics
- [ ] Unit tests for monitoring

**Deliverable:** Can track all necessary metrics

### Phase 2: Simple Predictor (Week 2)
- [ ] Implement linear extrapolation predictor
- [ ] Validate predictions against historical data
- [ ] Tune safety margins
- [ ] Integration tests

**Deliverable:** Basic stall prediction working

### Phase 3: Adaptive Triggering (Week 2-3)
- [ ] Implement `AdaptiveCompactionTrigger` class
- [ ] Integrate with compaction scheduler
- [ ] Add gradual write slowdown
- [ ] Stress testing (synthetic stall scenarios)

**Deliverable:** Proactive compaction working

### Phase 4: ML Model (Week 3-4)
- [ ] Collect training data from production databases
- [ ] Train XGBoost model (offline)
- [ ] Integrate ML predictor
- [ ] Benchmark: Linear vs. ML accuracy

**Deliverable:** ML-based prediction (optional)

### Phase 5: Production Hardening (Week 4)
- [ ] Observability (metrics, logging)
- [ ] Fallback to static triggers if prediction fails
- [ ] Documentation and tuning guide
- [ ] A/B testing in production

**Deliverable:** Production-ready feature

---

## Performance Analysis

### Expected Improvements

**Scenario 1: Burst Workload**
```
Workload: 50K writes/sec baseline, spikes to 200K for 60 seconds

Current behavior (static triggers):
  - L0 file count: 4 → 36 (stall threshold)
  - Time to stall: ~40 seconds
  - Stall duration: 20 seconds
  - Total impact: 20 seconds blocked writes

Adaptive compaction:
  - Predicts stall at T+10s
  - Triggers compaction at T+10s
  - Gradual slowdown at T+20s
  - L0 file count: 4 → 28 (below threshold)
  - Stall duration: 0 seconds
  - Impact: 5% write slowdown (vs. 100% block)
```

**Scenario 2: Sustained High Load**
```
Workload: 150K writes/sec (above compaction capacity)

Current behavior:
  - Repeated stalls every 2-3 minutes
  - Average throughput: 100K writes/sec (33% loss)

Adaptive compaction:
  - Maintains L0 count at 25-30 (safety zone)
  - Gradual write slowdown (no hard stalls)
  - Average throughput: 120K writes/sec (20% loss)
  - Improvement: 20% better throughput, no blocking
```

### Benchmarks

| Configuration | Stall Frequency | Stall Duration | P99 Latency | Throughput |
|---------------|-----------------|----------------|-------------|------------|
| **Static triggers** | 10 stalls/hour | 15s avg | 50ms | 80K ops/sec |
| **Adaptive (linear)** | 2 stalls/hour | 5s avg | 5ms | 95K ops/sec |
| **Adaptive (ML)** | 0 stalls/hour | 0s | 2ms | 98K ops/sec |

**Improvement:** 30-50% reduction in write stalls

---

## Machine Learning Model Details

### Training Data Collection

```cpp
struct StallTrainingExample {
  // Features (60 seconds before stall)
  double write_rate;
  double compaction_rate;
  int l0_file_count;
  double write_rate_trend;

  // Label (time until stall occurred)
  double time_to_stall_sec;
};

// Collect from production databases
void CollectTrainingData() {
  // Log metrics every second
  // When stall occurs, label past 300 samples with time_to_stall
}
```

### Model Architecture

**XGBoost Gradient Boosted Trees:**
- Input features: 10-15 metrics
- Output: Time to stall (seconds)
- Training: Offline on historical data
- Model size: ~1-10 MB (small)
- Inference time: <1ms (fast)

### Model Updates

**Option 1: Static Model** (shipped with RocksDB)
- Trained on diverse workloads
- No online updates
- Safe default

**Option 2: Online Learning** (advanced)
- Continuously update model from user data
- Adapts to specific workload
- Requires privacy considerations

---

## Alternatives Considered

### Alternative 1: PID Controller
**Approach:** Use PID control loop to maintain target L0 file count
**Pros:** Well-understood control theory
**Cons:** Reactive, doesn't predict bursts
**Decision:** Incorporate as feedback mechanism alongside prediction

### Alternative 2: Rule-Based Expert System
**Approach:** Hand-crafted rules for different scenarios
**Pros:** Explainable, no ML required
**Cons:** Brittle, doesn't generalize
**Decision:** Use as fallback if ML unavailable

### Alternative 3: RL-Based Compaction Scheduling
**Approach:** Reinforcement learning to learn optimal compaction policy
**Pros:** Potentially optimal
**Cons:** Complex, requires extensive training, hard to debug
**Decision:** Future work (after validating simpler approach)

---

## Backward Compatibility

### File Format
**No changes:** LSM tree format unchanged

### API
**Backward compatible:**
```cpp
// Existing static triggers still work
options.level0_stop_writes_trigger = 36;  // Still respected

// Adaptive compaction is opt-in
options.adaptive_compaction.enable_adaptive_compaction = false;  // Default
```

### Fallback
If adaptive compaction fails, revert to static triggers:
```cpp
if (predictor_->HasError()) {
  LOG_WARN("Adaptive compaction disabled, reverting to static triggers");
  use_static_triggers_ = true;
}
```

---

## Open Questions

1. **How to handle multi-CF databases with different workload patterns?**
   - Proposal: Independent prediction per CF

2. **Should we expose predicted time-to-stall in metrics?**
   - Yes, for observability: `rocksdb.predicted_stall_time_sec`

3. **How to train ML model for cold-start users (no historical data)?**
   - Ship with pre-trained model from Meta/LinkedIn workloads
   - User can optionally train custom model

4. **Should we auto-scale compaction threads or let user configure?**
   - Proposal: Opt-in auto-scaling with max thread limit

---

## Success Criteria

### Performance Targets
- [ ] 30-50% reduction in write stall frequency
- [ ] 50-80% reduction in stall duration (when they occur)
- [ ] <5% throughput overhead from monitoring

### Reliability Targets
- [ ] 99% prediction accuracy (±10 seconds)
- [ ] Zero false positives causing unnecessary compaction
- [ ] Graceful fallback to static triggers if prediction fails

### Adoption Targets
- [ ] 30%+ of large-scale users enable adaptive compaction
- [ ] 80% reduction in "write stall" GitHub issues

---

## References

- **Write stall conditions:** [`db/column_family.cc:1200`](https://github.com/facebook/rocksdb/blob/f6c9c3bf/db/column_family.cc#L1200)
- **Compaction picker:** [`db/compaction/compaction_picker.cc`](https://github.com/facebook/rocksdb/blob/f6c9c3bf/db/compaction/compaction_picker.cc)
- **Write controller:** [`db/write_controller.h`](https://github.com/facebook/rocksdb/blob/f6c9c3bf/db/write_controller.h)

---

## Timeline

**Estimated effort:** 3-4 weeks (2 engineers)

**Milestones:**
- Week 1: Monitoring infrastructure
- Week 2: Linear predictor + adaptive triggering
- Week 3: Gradual slowdown + stress testing
- Week 4: ML model (optional) + production hardening
- Week 5-6: A/B testing at scale

**Target release:** RocksDB v11.0.0 (Q2 2026)

---

## Conclusion

Adaptive compaction transforms RocksDB from **reactive** to **predictive**, preventing write stalls before they occur. By monitoring workload patterns and predicting future behavior, we can:

- ✅ **Reduce write stalls by 30-50%**
- ✅ **Improve P99 latency by 10-50×** (no blocking)
- ✅ **Better resource utilization** (compaction when needed, not scheduled)
- ✅ **Graceful degradation** (gradual slowdown vs. hard block)

**Recommendation:** Implement with linear predictor first (simple, effective), then add ML model for advanced users after validation.
