# Compaction Cost Estimator API

## Overview

The Compaction Cost Estimator API provides methods to predict the resource consumption of compaction operations before executing them. This enables better capacity planning, intelligent scheduling, and optimization of RocksDB configurations.

**Target Version:** 10.10.0
**RFC:** RFC-0008

## Motivation

Before this feature, users had no way to answer questions like:
- "How much I/O will this compaction generate?"
- "How long will compaction take?"
- "What's my write amplification factor?"

The Compaction Cost Estimator API solves this by providing **predictive** rather than **reactive** insights into compaction behavior.

## API Reference

### CompactionEstimate Struct

```cpp
struct CompactionEstimate {
  uint64_t input_bytes;                    // Total input file size
  uint64_t output_bytes;                   // Expected output size
  uint64_t estimated_io_bytes;             // Total I/O (read + write)
  double estimated_time_sec;               // Estimated duration
  double write_amplification_factor;       // WAF for this operation

  std::string ToString() const;            // Human-readable summary
};
```

### Methods

#### EstimateCompactionCost

Estimates the cost of compacting a specific level to the next level.

```cpp
CompactionEstimate EstimateCompactionCost(
    ColumnFamilyHandle* column_family,
    int level
);
```

**Parameters:**
- `column_family`: Column family to estimate (use `DefaultColumnFamily()` for default)
- `level`: Level to compact (compacts from `level` to `level+1`)

**Returns:** `CompactionEstimate` with predicted costs

**Example:**
```cpp
auto estimate = db->EstimateCompactionCost(db->DefaultColumnFamily(), 0);
std::cout << "L0→L1 compaction: " << estimate.ToString() << std::endl;
```

#### EstimateManualCompactionCost

Estimates the cost of a manual `CompactRange` operation.

```cpp
CompactionEstimate EstimateManualCompactionCost(
    const CompactRangeOptions& options,
    ColumnFamilyHandle* column_family,
    const Slice* begin,
    const Slice* end
);
```

**Parameters:**
- `options`: Same options used for `CompactRange`
- `column_family`: Column family to compact
- `begin`: Start of key range (`nullptr` = beginning)
- `end`: End of key range (`nullptr` = end)

**Returns:** `CompactionEstimate` with predicted costs

**Example:**
```cpp
CompactRangeOptions options;
auto estimate = db->EstimateManualCompactionCost(
    options, db->DefaultColumnFamily(), nullptr, nullptr);

if (estimate.estimated_time_sec < 3600) {  // Less than 1 hour
  db->CompactRange(options, nullptr, nullptr);
} else {
  std::cout << "Compaction too expensive, scheduling for off-hours\n";
}
```

#### EstimateWriteAmplificationFactor

Estimates the overall write amplification factor for the current LSM tree configuration.

```cpp
double EstimateWriteAmplificationFactor(
    ColumnFamilyHandle* column_family
);
```

**Parameters:**
- `column_family`: Column family to analyze

**Returns:** Estimated WAF (e.g., 10.0 means 10x amplification)

**Example:**
```cpp
double waf = db->EstimateWriteAmplificationFactor(db->DefaultColumnFamily());
std::cout << "For 100GB user writes, expect "
          << (100 * waf) << "GB disk writes\n";
```

## Use Cases

### 1. Capacity Planning

```cpp
// Estimate total WAF for your configuration
double waf = db->EstimateWriteAmplificationFactor(cf);

// Calculate disk usage
uint64_t user_writes_per_day_gb = 100;
uint64_t actual_disk_writes_gb = user_writes_per_day_gb * waf;

std::cout << "Daily disk writes: " << actual_disk_writes_gb << "GB\n";
std::cout << "Monthly: " << actual_disk_writes_gb * 30 << "GB\n";
```

### 2. Manual Compaction Scheduling

```cpp
// Check if compaction fits in maintenance window
auto estimate = db->EstimateManualCompactionCost(options, cf, nullptr, nullptr);

if (estimate.estimated_time_sec < maintenance_window_seconds) {
  db->CompactRange(options, cf, nullptr, nullptr);
} else {
  schedule_for_later();
}
```

### 3. Configuration Tuning

```cpp
// Compare different configurations
for (int mult = 5; mult <= 15; mult += 5) {
  options.max_bytes_for_level_multiplier = mult;
  double waf = EstimateWAFForConfig(options);
  std::cout << "Multiplier " << mult << ": WAF = " << waf << "x\n";
}
```

### 4. Cost-Based Optimization

```cpp
// Only compact if cost is acceptable
auto estimate = db->EstimateCompactionCost(cf, level);

if (estimate.estimated_io_bytes < io_budget_bytes) {
  trigger_compaction(level);
} else {
  defer_compaction(level);
}
```

### 5. Monitoring and Alerting

```cpp
// Alert if WAF exceeds threshold
double waf = db->EstimateWriteAmplificationFactor(cf);
if (waf > 20.0) {
  alert("High write amplification detected: " + std::to_string(waf));
  suggest_config_tuning();
}
```

## Implementation Details

### Estimation Methodology

1. **Input Bytes:** Sum of all file sizes in the source level
2. **Overlap Calculation:** Files in next level that overlap with source level
3. **Output Bytes:** `input_bytes + overlap_bytes` (conservative estimate)
4. **I/O Bytes:** `input_bytes + overlap_bytes + output_bytes` (read + write)
5. **Time Estimation:** Based on 100 MB/s I/O throughput (configurable)
6. **WAF:** `output_bytes / input_bytes`

### Performance Characteristics

- **Overhead:** <1ms per estimate (metadata-only, no I/O)
- **Accuracy:** Within ±20% of actual cost (empirical target)
- **Thread Safety:** Safe for concurrent use (uses DB mutex)

## Example Code

See [`examples/compaction_estimator_example.cc`](examples/compaction_estimator_example.cc) for a comprehensive example demonstrating all use cases.

To build and run:
```bash
make compaction_estimator_example
./compaction_estimator_example
```

## Limitations and Considerations

### What the API Does NOT Account For

1. **Dynamic Factors:**
   - Current system load
   - Disk I/O contention
   - CPU availability
   - Background compactions

2. **Data Characteristics:**
   - Compressibility
   - Duplicate keys/deletions (affects actual output size)
   - Tombstone density

3. **Runtime Variability:**
   - Cache effects
   - Throttling
   - Hardware differences

### Best Practices

1. **Use as a Guide, Not Gospel:** Estimates are predictions, not guarantees
2. **Add Safety Margins:** Use 1.2-1.5x buffer for critical operations
3. **Validate Empirically:** Compare estimates with actual costs in your workload
4. **Monitor Trends:** Track estimate accuracy over time
5. **Combine with Metrics:** Use alongside runtime statistics for best results

## Testing

Unit tests are available in [`db/db_compaction_test.cc`](db/db_compaction_test.cc):
- `EstimateCompactionCostBasic`
- `EstimateCompactionCostEmptyLevel`
- `EstimateCompactionCostInvalidLevel`
- `EstimateManualCompactionCostBasic`
- `EstimateManualCompactionCostWithRange`
- `EstimateWriteAmplificationFactor`
- `EstimateCompactionCostWithMultipleLevels`
- `EstimateCompactionCostConsistency`

Run tests:
```bash
make db_compaction_test
./db_compaction_test --gtest_filter="*Estimate*"
```

## Future Enhancements

Potential improvements for future versions:

1. **Configurable I/O Throughput:** Allow users to specify expected throughput
2. **Hardware-Aware Estimates:** Account for SSD vs HDD characteristics
3. **Workload-Specific Tuning:** Learn from historical compaction data
4. **CPU Cost Estimation:** Include compression/decompression costs
5. **Network-Aware:** For remote storage scenarios
6. **Real-Time Feedback:** Update estimates based on actual compaction results

## References

- **RFC-0008:** Original design document
- **LSM Tree Theory:** Write amplification analysis
- **RocksDB Tuning Guide:** Configuration best practices
- **CompactRange Documentation:** Manual compaction options

## Support

For questions, issues, or feature requests:
- File an issue on GitHub
- Consult RocksDB documentation
- Join the RocksDB community forums

---

**Version:** 1.0
**Last Updated:** 2025-11-17
**Status:** Implemented
