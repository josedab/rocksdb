# RFC-0008: Compaction Cost Estimator API

**Status:** Draft
**Author:** RocksDB Analysis Team
**Created:** 2025-11-17
**Target Version:** 10.10.0
**Category:** Developer Experience, Planning
**Priority:** Medium (⭐⭐)

---

## Summary

Provide an API to estimate compaction cost (I/O, time, WAF) before executing, helping users understand trade-offs and plan resource allocation.

**One-sentence pitch:** "Predict compaction cost before running it—plan capacity accurately."

---

## Motivation

### Current Problem

Users ask:
- "How much I/O will this compaction generate?"
- "How long will compaction take?"
- "What's my write amplification?"

**No way to answer without running compaction first.**

---

## Detailed Design

### API

```cpp
class DB {
 public:
  struct CompactionEstimate {
    uint64_t input_bytes;
    uint64_t output_bytes;
    uint64_t estimated_io_bytes;  // Total I/O (read + write)
    double estimated_time_sec;
    double write_amplification_factor;

    std::string ToString() const {
      return "Input: " + std::to_string(input_bytes / 1024 / 1024) + "MB, " +
             "Output: " + std::to_string(output_bytes / 1024 / 1024) + "MB, " +
             "I/O: " + std::to_string(estimated_io_bytes / 1024 / 1024) + "MB, " +
             "Time: " + std::to_string(estimated_time_sec) + "s, " +
             "WAF: " + std::to_string(write_amplification_factor) + "x";
    }
  };

  // Estimate cost of compacting a level
  CompactionEstimate EstimateCompactionCost(
      ColumnFamilyHandle* cf,
      int level);

  // Estimate cost of manual compaction
  CompactionEstimate EstimateManualCompactionCost(
      const CompactRangeOptions& options,
      ColumnFamilyHandle* cf,
      const Slice* begin,
      const Slice* end);

  // Estimate total WAF for current configuration
  double EstimateWriteAmplificationFactor(ColumnFamilyHandle* cf);
};
```

### Usage

```cpp
// Before running compaction
auto estimate = db->EstimateCompactionCost(cf, 1);
std::cout << "Compaction L1→L2 will:\n"
          << "  - Read: " << estimate.input_bytes / 1024 / 1024 << "MB\n"
          << "  - Write: " << estimate.output_bytes / 1024 / 1024 << "MB\n"
          << "  - Take: " << estimate.estimated_time_sec << " seconds\n"
          << "  - WAF: " << estimate.write_amplification_factor << "x\n";

// Decide whether to proceed
if (estimate.estimated_time_sec > 300) {
  std::cout << "Compaction too expensive, deferring...\n";
} else {
  db->CompactRange(CompactRangeOptions(), cf, nullptr, nullptr);
}
```

### Implementation

```cpp
CompactionEstimate DBImpl::EstimateCompactionCost(ColumnFamilyHandle* cf,
                                                    int level) {
  auto* cfd = static_cast<ColumnFamilyHandleImpl*>(cf)->cfd();
  auto* vstorage = cfd->current()->storage_info();

  // Get files in level and level+1
  const auto& l_files = vstorage->LevelFiles(level);
  const auto& lplus1_files = vstorage->LevelFiles(level + 1);

  // Calculate overlapping bytes
  uint64_t input_bytes = 0;
  uint64_t output_bytes = 0;

  for (const auto* file : l_files) {
    input_bytes += file->fd.GetFileSize();

    // Find overlapping files in level+1
    auto overlapping = vstorage->GetOverlappingInputs(level + 1,
                                                       file->smallest,
                                                       file->largest);
    for (const auto* overlap_file : overlapping) {
      output_bytes += overlap_file->fd.GetFileSize();
    }
  }

  // Estimate I/O: read input + output, write new files
  uint64_t estimated_io = input_bytes + output_bytes * 2;

  // Estimate time based on I/O throughput
  double io_throughput_mb_per_sec = 100.0;  // Configurable
  double estimated_time_sec =
      (estimated_io / 1024.0 / 1024.0) / io_throughput_mb_per_sec;

  // Calculate WAF for this compaction
  double waf = static_cast<double>(output_bytes) / input_bytes;

  return {
    .input_bytes = input_bytes,
    .output_bytes = output_bytes,
    .estimated_io_bytes = estimated_io,
    .estimated_time_sec = estimated_time_sec,
    .write_amplification_factor = waf
  };
}

double DBImpl::EstimateWriteAmplificationFactor(ColumnFamilyHandle* cf) {
  // Calculate cumulative WAF across all levels
  double total_waf = 1.0;  // Start with initial write

  auto* cfd = static_cast<ColumnFamilyHandleImpl*>(cf)->cfd();
  int num_levels = cfd->NumberLevels();

  for (int level = 0; level < num_levels - 1; ++level) {
    // WAF per level ≈ (level_size + overlapping_next_level) / level_size
    uint64_t level_bytes = GetLevelBytes(cfd, level);
    uint64_t overlap_bytes = EstimateOverlap(cfd, level, level + 1);

    if (level_bytes > 0) {
      double level_waf = 1.0 + (static_cast<double>(overlap_bytes) / level_bytes);
      total_waf *= level_waf;
    }
  }

  return total_waf;
}
```

---

## Use Cases

### 1. Capacity Planning
```cpp
// Estimate total WAF for configuration
auto waf = db->EstimateWriteAmplificationFactor(cf);
std::cout << "With current config, expect " << waf << "x write amplification\n";
std::cout << "For 100GB user writes, actual disk writes: "
          << 100 * waf << "GB\n";
```

### 2. Manual Compaction Scheduling
```cpp
// Estimate before manual compaction
auto estimate = db->EstimateManualCompactionCost(options, cf, nullptr, nullptr);
if (estimate.estimated_time_sec < 3600) {  // <1 hour
  db->CompactRange(options, cf, nullptr, nullptr);
} else {
  std::cout << "Compaction too long, scheduling for off-hours\n";
}
```

### 3. Configuration Tuning
```cpp
// Compare WAF for different level multipliers
for (int mult = 5; mult <= 15; ++mult) {
  options.max_bytes_for_level_multiplier = mult;
  double waf = EstimateWAFForOptions(options);
  std::cout << "Multiplier " << mult << ": WAF = " << waf << "x\n";
}
```

---

## Performance Impact

**Overhead:** <1ms per estimate (read metadata only, no I/O)

---

## Implementation Plan

**Effort:** 1-2 weeks

- Week 1: Implement estimation logic + API
- Week 2: Validation + documentation + examples

---

## Success Criteria

- [ ] Estimates within ±20% of actual cost
- [ ] <1ms overhead per estimate
- [ ] Helps 50%+ of users tune configurations

---

## Conclusion

Compaction cost estimation provides **visibility into RocksDB internals**:
- ✅ Plan capacity accurately
- ✅ Understand WAF trade-offs
- ✅ Schedule manual compactions intelligently
- ✅ Educational tool (learn LSM behavior)

**Recommendation:** Implement as educational + planning tool.
