# Lock Contention Profiler

RocksDB includes a built-in lock profiler to help identify mutex contention hotspots in production without requiring external profiling tools.

## Overview

The lock profiler tracks per-mutex statistics including:
- Lock acquisition count
- Contention count (times a thread had to wait)
- Total and average wait times
- Total and average hold times
- Maximum wait time

This information helps identify bottlenecks and guide optimization efforts.

## Enabling Lock Profiling

Lock profiling is controlled by two DBOptions:

```cpp
Options options;

// Enable lock profiling (default: false)
options.enable_lock_profiling = true;

// Set sampling rate (default: 1 = 100% sampling)
// Higher values reduce overhead but provide less detail
// e.g., 100 = 1% sampling
options.lock_profiling_sample_rate = 1;

DB* db;
DB::Open(options, "/path/to/db", &db);
```

## Performance Impact

| Configuration | Overhead |
|--------------|----------|
| Disabled (default) | 0% |
| Enabled with 10% sampling | <1% |
| Enabled with 100% sampling | 5-10% |

**Recommendation:** Use sampling (rate 10-100) in production to minimize overhead while still capturing useful data.

## Getting Statistics

Use the `GetLockContentionStats()` API to retrieve profiling data:

```cpp
// Get top 10 mutexes by total wait time
std::vector<LockStats> stats = db->GetLockContentionStats(10);

for (const auto& s : stats) {
  printf("%s:\n", s.mutex_name.c_str());
  printf("  Lock count: %lu\n", s.lock_count);
  printf("  Contentions: %lu\n", s.contention_count);
  printf("  Contention rate: %.2f%%\n", s.GetContentionRate() * 100.0);
  printf("  Total wait: %lu us\n", s.total_wait_time_us);
  printf("  Avg wait: %lu us\n", s.GetAvgWaitTimeUs());
  printf("  Max wait: %lu us\n", s.max_wait_time_us);
  printf("  Avg hold: %lu us\n", s.GetAvgHoldTimeUs());
}
```

## Resetting Statistics

You can reset the profiler to clear accumulated statistics:

```cpp
db->ResetLockProfiler();
```

This is useful for:
- A/B testing different configurations
- Focusing on a specific time period
- Clearing stale data after warmup

## Interpreting Results

### Key Metrics

1. **Contention Rate** = `contention_count / lock_count`
   - High rate (>50%) indicates frequent lock contention
   - Consider lock-free alternatives or finer-grained locking

2. **Average Wait Time** = `total_wait_time_us / contention_count`
   - High values suggest lock is held for long periods
   - Consider reducing critical section duration

3. **Total Wait Time**
   - Mutexes are sorted by this metric (most impactful first)
   - Focus optimization efforts on top mutexes

### Common Patterns

#### High Contention, Low Wait Time
```
Contention rate: 80%
Avg wait time: 10 us
```
**Diagnosis:** Mutex is frequently contested but released quickly.
**Solution:** Consider lock-free data structures or batching operations.

#### Low Contention, High Wait Time
```
Contention rate: 5%
Avg wait time: 1000 us
```
**Diagnosis:** Rare contention but long critical sections.
**Solution:** Optimize code within critical section or use read-write locks.

#### db_mutex Hotspot
```
db_mutex: 10ms total wait, 50% contention rate
```
**Diagnosis:** Main database mutex is a bottleneck.
**Solutions:**
- Increase write buffer size to reduce flush frequency
- Use `options.max_write_buffer_number` to reduce stalls
- Consider `options.enable_pipelined_write`

## Example Use Cases

### 1. Production Debugging

Enable with sampling during normal operations:
```cpp
options.enable_lock_profiling = true;
options.lock_profiling_sample_rate = 100;  // 1% sampling
```

Periodically check for hotspots:
```cpp
auto stats = db->GetLockContentionStats(5);
if (!stats.empty() && stats[0].total_wait_time_us > 1000000) {
  // Log warning if top mutex has >1s total wait
  LOG(WARNING) << "Lock contention detected: " << stats[0].mutex_name;
}
```

### 2. Performance Testing

Enable full sampling during benchmarks:
```cpp
options.enable_lock_profiling = true;
options.lock_profiling_sample_rate = 1;  // 100% sampling

// Run workload
RunBenchmark();

// Analyze results
auto stats = db->GetLockContentionStats(10);
// Export to monitoring system or analyze locally
```

### 3. A/B Testing

Compare lock contention before and after configuration changes:
```cpp
// Baseline
db->ResetLockProfiler();
RunWorkload();
auto baseline = db->GetLockContentionStats(10);

// Apply changes
db->SetOptions({{"write_buffer_size", "128000000"}});

// Measure again
db->ResetLockProfiler();
RunWorkload();
auto after = db->GetLockContentionStats(10);

// Compare total wait times
```

## Limitations

1. **Single-threaded workloads:** In single-threaded applications, contention will be zero. The profiler is most useful for multi-threaded scenarios.

2. **Sampling accuracy:** With high sampling rates (e.g., 100), some short-lived contention events may be missed.

3. **Overhead:** Even with sampling, there is some overhead. Disable in performance-critical paths if necessary.

4. **Named mutexes only:** Only mutexes with names set via `SetLockProfiler()` are tracked. The main `db_mutex` is automatically tracked when profiling is enabled.

## Related Options

- `options.enable_thread_tracking` - Track thread states (complementary feature)
- `options.stats` - General RocksDB statistics (includes some lock-related counters)
- `options.enable_pipelined_write` - Can reduce db_mutex contention

## Further Reading

- [RocksDB Tuning Guide](https://github.com/facebook/rocksdb/wiki/RocksDB-Tuning-Guide)
- [Performance and Benchmarks](https://github.com/facebook/rocksdb/wiki/Performance-Benchmarks)
- See `examples/lock_profiler_example.cc` for a complete working example
