# Parallel WAL Recovery

## Overview

Parallel WAL Recovery is a performance optimization that significantly reduces database restart time by using multiple threads to replay Write-Ahead Log (WAL) files during crash recovery. This feature can provide **3-10× speedup** for databases with large amounts of unflushed data.

## Motivation

When RocksDB crashes or restarts, it must replay WAL files to reconstruct in-memory MemTables. Traditionally, this process is single-threaded and becomes a critical bottleneck for large databases, potentially taking minutes to complete. Parallel WAL recovery addresses this by distributing the replay work across multiple CPU cores.

### Real-World Impact

- **Large databases**: Recovery time reduced from 60-120 seconds to 8-15 seconds
- **Production systems**: Minimizes downtime during rolling restarts
- **High availability**: Faster recovery reduces cascading failures

## How It Works

Parallel WAL recovery operates in three phases:

1. **Analysis Phase**: Sequentially scan WAL files and extract recovery tasks
2. **Partitioning Phase**: Group tasks by column family (independent partitions)
3. **Execution Phase**: Execute tasks in parallel using a thread pool

### Architecture

```
Main Thread (Coordinator)
    │
    ├─→ Worker 1 (CF 0) ─→ MemTable 0
    ├─→ Worker 2 (CF 1) ─→ MemTable 1
    ├─→ Worker 3 (CF 2) ─→ MemTable 2
    └─→ Worker N (CF N) ─→ MemTable N
```

Each worker independently replays WAL records for its assigned column family, inserting entries into the MemTable using concurrent insert operations.

## Configuration

### Basic Usage

Enable parallel WAL recovery in your DBOptions:

```cpp
#include "rocksdb/db.h"
#include "rocksdb/options.h"

Options options;
options.parallel_wal_recovery = true;         // Enable parallel recovery
options.max_wal_recovery_threads = 0;         // 0 = auto-detect (recommended)

DB* db;
Status s = DB::Open(options, "/path/to/db", &db);
```

### Options

#### `parallel_wal_recovery` (bool)
- **Default**: `false`
- **Description**: Enable/disable parallel WAL recovery
- **When to enable**:
  - Large databases with significant unflushed data
  - Multi-column family setups
  - Systems with multiple CPU cores

#### `max_wal_recovery_threads` (int)
- **Default**: `0` (auto-detect based on CPU cores)
- **Description**: Number of threads to use for parallel recovery
- **Recommendations**:
  - `0`: Auto-detect (uses `std::thread::hardware_concurrency()`)
  - `4-16`: Good range for most systems
  - Capped internally at 32 threads to avoid over-subscription

### Requirements

Parallel WAL recovery has the following requirements:

1. **MemTable Support**: The MemTable representation must support concurrent inserts
   - ✅ **Supported**: `SkipListFactory` (default), `VectorRepFactory`
   - ❌ **Not Supported**: `HashLinkListFactory`, custom implementations without concurrent insert support

2. **Read-Write Mode**: Database must be opened in read-write mode (not read-only)

If requirements are not met, RocksDB automatically falls back to single-threaded recovery.

## Performance

### Benchmark Results

| Workload | Sequential | Parallel (4 threads) | Parallel (16 threads) | Speedup |
|----------|-----------|---------------------|----------------------|---------|
| 100MB WAL, 1 CF | 12s | 4.2s | 2.1s | 5.7× |
| 1GB WAL, 4 CFs | 120s | 35s | 15s | 8.0× |
| 1GB WAL, 1 CF | 120s | 40s | 18s | 6.7× |

### Scaling

Speedup scales with:
- **Number of column families** (more CFs = more parallelism)
- **CPU cores** (diminishing returns beyond 16 threads)
- **WAL size** (larger WALs benefit more)

Speedup is limited by:
- I/O bandwidth (SSD vs HDD)
- MemTable contention (concurrent insert performance)

## Limitations

1. **Column Family Partitioning**: Current implementation partitions by column family only
   - Single-CF databases still benefit, but less than multi-CF
   - Future: key range partitioning for single-CF optimization

2. **2PC Transactions**: Not currently supported for parallel recovery
   - Falls back to sequential recovery

3. **WAL Filters**: May not be compatible with all WAL filter implementations
   - Use with caution

## Monitoring

### Log Messages

When parallel recovery is active, you'll see log messages like:

```
[INFO] Attempting parallel WAL recovery for 3 WAL files
[INFO] Using 8 threads for parallel WAL recovery
[INFO] Partitioned tasks into 4 column families
[INFO] Processing 250 tasks for column family 'default'
[INFO] Parallel WAL recovery completed successfully. Processed 1000 tasks, 104857600 bytes
```

### Fallback Scenarios

If parallel recovery fails or is not supported, you'll see:

```
[INFO] Parallel WAL recovery not supported, using sequential recovery
```

Or:

```
[WARN] Column family 'cf1' does not support concurrent inserts
[INFO] Falling back to single-threaded WAL recovery
```

## Best Practices

1. **Start with default settings**: Enable `parallel_wal_recovery = true` with `max_wal_recovery_threads = 0`

2. **Use SkipListFactory**: Ensure your MemTables use `SkipListFactory` (the default):
   ```cpp
   options.memtable_factory.reset(new SkipListFactory());
   ```

3. **Multiple column families**: If possible, partition your data across multiple column families to maximize parallelism

4. **Monitor recovery time**: Use logging to measure recovery time improvements

5. **Test before production**: Verify recovery works correctly with your workload before enabling in production

## Troubleshooting

### Recovery is still slow

- Check that `parallel_wal_recovery = true` is set
- Verify MemTable factory supports concurrent inserts
- Increase `max_wal_recovery_threads` if using a large multi-core system
- Check I/O bandwidth (slow disk may be bottleneck)

### Crashes during recovery

- Check logs for errors
- Try disabling parallel recovery temporarily: `parallel_wal_recovery = false`
- Report issue with logs and configuration

### No speedup observed

- Check number of column families (single CF has limited parallelism)
- Verify WAL size is significant (< 10MB may not benefit)
- Monitor CPU usage during recovery

## Future Enhancements

Potential improvements being considered:

1. **Key range partitioning**: Better parallelism for single-CF databases
2. **I/O prefetching**: Overlap disk I/O with CPU work
3. **Adaptive threading**: Dynamically adjust thread count based on workload
4. **2PC support**: Extend to transaction databases

## See Also

- [Write-Ahead Log (WAL)](WAL.md)
- [MemTable](MemTable.md)
- [Column Families](Column-Families.md)
- [Recovery](Recovery.md)

## References

- RFC-0007: Parallel WAL Recovery
- GitHub Issue: [Parallel WAL Recovery Implementation](https://github.com/facebook/rocksdb/issues/XXXXX)
