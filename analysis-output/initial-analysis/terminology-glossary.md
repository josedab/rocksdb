# RocksDB Terminology Glossary

**Analysis Date:** 2025-11-17
**Commit SHA:** `f6c9c3bf1cf05096e8ff8c03ded60c1e199edbb7`

---

## Core Concepts

### LSM Tree (Log-Structured Merge Tree)
**Definition:** A data structure optimized for write-heavy workloads by deferring expensive merge operations to background processing.

**How it works:**
1. Writes go to an in-memory structure (MemTable)
2. When full, MemTable is flushed to disk as immutable sorted file (SST)
3. Background compaction merges files across levels
4. Reads check MemTable → Immutable MemTables → L0 → L1 → ... → LN

**Trade-offs:**
- ✅ Fast writes (append-only, sequential I/O)
- ✅ Good compression (sorted runs enable compression)
- ⚠️ Read amplification (must check multiple levels)
- ⚠️ Write amplification (data rewritten during compaction)

---

## Amplification Factors

### WAF (Write Amplification Factor)
**Definition:** Ratio of bytes written to storage vs. bytes written by user.

**Example:** User writes 1GB, but compaction rewrites data 10 times → WAF = 10×

**Typical Values:**
- Level compaction: 10-30× (each byte rewritten ~10 times)
- Universal compaction: 5-15× (fewer rewrites)
- FIFO compaction: 1× (no compaction)

**Why it matters:** Higher WAF = more disk I/O, faster SSD wear-out

### RAF (Read Amplification Factor)
**Definition:** Number of disk reads required for a single user read.

**Example:** Point lookup checks MemTable + L0 (4 files) + L1 (1 file) = 5 reads → RAF = 5

**Typical Values:**
- Level compaction: O(log N) levels (bounded)
- Universal compaction: O(N) sorted runs (can be high)
- FIFO compaction: O(1) (single file)

**Mitigation:** Bloom filters reduce actual I/O by filtering non-existent keys

### SAF (Space Amplification Factor)
**Definition:** Ratio of database size on disk vs. logical data size.

**Example:** 100GB logical data, 130GB on disk → SAF = 1.3× (30% overhead)

**Causes:**
- Compaction in progress (temporary files)
- Stale data not yet compacted away
- Internal metadata

**Typical Values:** 1.1-1.5× for level compaction

---

## Data Structures

### MemTable
**Definition:** In-memory write buffer (default: 64MB-256MB) using a skiplist data structure.

**Lifecycle:**
1. **Active MemTable:** Receives all writes
2. **Immutable MemTable:** Full, waiting to flush
3. **Flushed to L0:** Becomes SST file

**Variants:**
- `SkipListRep` (default): Lock-free skiplist, O(log N) ops
- `HashSkipListRep`: Hash table + skiplist, faster prefix lookups
- `VectorRep`: Sorted vector, bulk load optimization

**Configuration:** `write_buffer_size` (per MemTable), `max_write_buffer_number` (max count)

### SST (Sorted String Table)
**Definition:** Immutable on-disk file containing sorted key-value pairs.

**Structure (BlockBased format):**
```
[Data Blocks] → Compressed key-value pairs
[Index Block] → Maps key range → data block offset
[Filter Block] → Bloom filter for existence checks
[Meta Block] → File metadata (compression, stats)
[Footer] → Fixed 48-byte trailer
```

**Typical Size:** 64MB-256MB per file

**Formats Available:**
- **BlockBased** (default): General purpose, compressed blocks
- **Plain**: Memory-mapped, prefix-optimized
- **Cuckoo**: Hash-based, static workloads only

### SkipList
**Definition:** Probabilistic data structure providing O(log N) search/insert without rebalancing.

**Why RocksDB uses it:**
- Lock-free concurrent inserts
- No rebalancing (unlike B-trees)
- Cache-friendly (linear memory layout)

**Implementation:** `memtable/skiplist.h` (lock-free variant)

---

## Compaction

### Compaction
**Definition:** Background process that merges SST files to reduce read amplification and reclaim space.

**Goals:**
1. Merge overlapping data from multiple files
2. Remove deleted keys (tombstones)
3. Apply merge operators
4. Enforce level size targets

**Types:** Level, Universal, FIFO (see Compaction Strategies below)

### Compaction Strategies

#### Level-Based Compaction (Default)
**How it works:**
- Files organized into levels: L0, L1, L2, ..., LN
- Each level ~10× larger than previous
- L0 has overlapping files; L1+ are non-overlapping
- Compaction: Pick files from Li + overlapping files in Li+1 → merge → write to Li+1

**Trade-offs:**
- ✅ Bounded read amplification (O(log N) levels)
- ✅ Predictable space usage
- ⚠️ Higher write amplification (~10-30×)

**Best for:** General-purpose workloads, random access patterns

**Configuration:**
```cpp
options.compaction_style = kCompactionStyleLevel;
options.level0_file_num_compaction_trigger = 4;
options.max_bytes_for_level_base = 256MB;
options.max_bytes_for_level_multiplier = 10;
```

#### Universal Compaction
**How it works:**
- All files at level 0
- Compaction triggered by size ratio or file count
- Merges multiple similar-sized files into one larger file

**Trade-offs:**
- ✅ Lower write amplification (~5-15×)
- ✅ Better write throughput
- ⚠️ Higher read amplification (more files to check)
- ⚠️ Temporary space spikes (during compaction)

**Best for:** Write-heavy workloads, can tolerate temporary space usage

**Configuration:**
```cpp
options.compaction_style = kCompactionStyleUniversal;
options.compaction_options_universal.size_ratio = 10;
```

#### FIFO Compaction
**How it works:**
- No merging, just delete oldest files when size limit exceeded
- Simple TTL-based expiration

**Trade-offs:**
- ✅ Minimal write amplification (1×)
- ✅ Predictable latency (no compaction stalls)
- ⚠️ No space reclamation (deleted keys remain until file dropped)
- ⚠️ No merging (stale data not compacted)

**Best for:** Time-series data, logs, caching (TTL-based)

**Configuration:**
```cpp
options.compaction_style = kCompactionStyleFIFO;
options.compaction_options_fifo.max_table_files_size = 10GB;
options.compaction_options_fifo.ttl = 24 * 3600; // 24 hours
```

### Subcompaction
**Definition:** Parallel compaction where a single compaction job is split into multiple ranges processed concurrently.

**Example:** L0→L1 compaction split into 4 key ranges, each processed by separate thread

**Configuration:** `max_subcompactions` (default: 1, set to CPU count for parallelism)

---

## Versioning & State Management

### Version
**Definition:** Immutable snapshot of the LSM tree state at a point in time.

**Contains:**
- List of SST files at each level
- File metadata (key range, size, sequence numbers)
- Deleted files (for cleanup)

**Purpose:** Enables consistent reads (snapshots) while compaction modifies files

### VersionSet
**Definition:** Manages all versions of the LSM tree.

**Responsibilities:**
- Tracks current version (for new reads)
- Keeps old versions alive (for active snapshots/iterators)
- Applies version edits (from compaction, flush)
- Persists version history to manifest file

**File:** `db/version_set.{h,cc}` (critical, 9843 LOC combined)

### VersionEdit
**Definition:** Atomic change to the LSM tree state.

**Operations:**
- Add file: `AddFile(level, file_metadata)`
- Delete file: `DeleteFile(level, file_number)`
- Update metadata: Log number, sequence number, etc.

**Persistence:** Written to manifest file (durability)

### Manifest
**Definition:** Log file containing sequence of VersionEdits (LSM tree history).

**Format:** Append-only log of VersionEdit records

**Recovery:** On DB open, replay manifest to reconstruct current LSM state

**File name:** `MANIFEST-<number>` (e.g., `MANIFEST-000001`)

### SuperVersion
**Definition:** Atomic snapshot combining current Version + MemTable + Immutable MemTables.

**Purpose:** Enables lock-free reads by grabbing a single consistent view

**Lifetime:** Reference-counted, released when reads complete

---

## Write Path Concepts

### WAL (Write-Ahead Log)
**Definition:** Append-only log file ensuring durability before MemTable writes.

**Sequence:**
1. Append to WAL (sync to disk if WriteOptions::sync = true)
2. Insert into MemTable
3. Return success to user

**Format:** CRC32 + Size + Type + Payload (see `db/log_format.h`)

**Recovery:** On crash, replay WAL to reconstruct MemTable

**File name:** `<number>.log` (e.g., `000015.log`)

### WriteBatch
**Definition:** Container for multiple write operations (Put, Delete, Merge) executed atomically.

**Atomicity:** All operations in batch succeed or fail together

**Example:**
```cpp
WriteBatch batch;
batch.Put("key1", "value1");
batch.Put("key2", "value2");
batch.Delete("key3");
db->Write(WriteOptions(), &batch);
```

**Internal format:** Sequence of operations with count prefix

### WriteThread
**Definition:** Coordinates parallel writes to MemTable and WAL.

**Optimization:** Batches concurrent writes into groups (reduces WAL syncs)

**State Machine:**
```
INIT → GROUP_LEADER → MEMTABLE_WRITER → COMPLETED
```

- **Group Leader:** Writes WAL for entire group
- **Parallel Writers:** Insert into MemTable concurrently

**File:** `db/write_thread.{h,cc}`

### Sequence Number (SequenceNumber)
**Definition:** Monotonically increasing counter assigned to each write operation.

**Purpose:**
- Establishes write ordering
- Enables MVCC (Multi-Version Concurrency Control)
- Snapshots capture sequence number for consistent reads

**Range:** 64-bit unsigned integer (starts at 0)

**Internal Key Format:** `user_key + sequence_number + value_type`

---

## Read Path Concepts

### Snapshot
**Definition:** Consistent point-in-time view of the database.

**How it works:** Captures current sequence number; reads ignore newer writes

**Example:**
```cpp
const Snapshot* snapshot = db->GetSnapshot();
ReadOptions ro;
ro.snapshot = snapshot;
db->Get(ro, "key", &value); // Sees data as of snapshot time
db->ReleaseSnapshot(snapshot);
```

**Cost:** Nearly free (just increments reference count on Version)

### Iterator
**Definition:** Cursor for traversing keys in sorted order.

**Operations:**
- `SeekToFirst()`, `SeekToLast()`, `Seek(key)`
- `Next()`, `Prev()`
- `Valid()`, `key()`, `value()`

**Example:**
```cpp
Iterator* it = db->NewIterator(ReadOptions());
for (it->SeekToFirst(); it->Valid(); it->Next()) {
    process(it->key(), it->value());
}
delete it;
```

**Types:**
- `DBIter`: User-facing iterator (handles tombstones, merges)
- `InternalIterator`: Internal iterator (raw keys with seqno)
- `MergingIterator`: Merges multiple sources (memtable + SSTs)

### Get Context
**Definition:** State object passed through read path to accumulate results.

**Contains:**
- Target key
- Value buffer
- Merge operands (if applicable)
- Statistics/profiling data

**File:** `table/get_context.{h,cc}`

---

## Filtering & Optimization

### Bloom Filter
**Definition:** Probabilistic data structure for existence checks (reduces unnecessary I/O).

**How it works:**
- Hash key to K bit positions
- Check if all K bits are set
- **False positive possible** (says "maybe exists")
- **False negative impossible** (never misses existing keys)

**Configuration:**
```cpp
options.table_factory.reset(NewBlockBasedTableFactory(table_options));
table_options.filter_policy.reset(NewBloomFilterPolicy(10)); // 10 bits per key
```

**Trade-off:** More bits = lower false positive rate but higher memory

**Typical:** 10 bits/key ≈ 1% false positive rate

### Block Cache
**Definition:** In-memory cache for decompressed SST data blocks.

**Purpose:** Avoid repeated decompression and disk I/O

**Eviction:** LRUCache (traditional) or HyperClockCache (default since v10.7)

**Configuration:**
```cpp
std::shared_ptr<Cache> cache = HyperClockCacheOptions(512MB).MakeSharedCache();
table_options.block_cache = cache;
```

**Recommended:** Share cache across all column families and DB instances

### Ribbon Filter
**Definition:** Modern alternative to Bloom filters with better space efficiency.

**Advantage:** ~30% less memory for same false positive rate

**Status:** Available but Bloom still default (proven reliability)

---

## Transactions

### ACID
**Definition:** Atomicity, Consistency, Isolation, Durability guarantees for transactions.

**RocksDB support:**
- ✅ Atomicity: WriteBatch or Transaction API
- ✅ Consistency: User-defined constraints
- ✅ Isolation: Snapshot isolation or serializable
- ✅ Durability: WAL with sync

### Optimistic Transaction
**Definition:** Lock-free transaction that detects conflicts at commit time.

**How it works:**
1. Read phase: Track read keys
2. Write phase: Buffer writes locally
3. Commit: Validate no conflicts, then commit WriteBatch

**Conflict detection:** Checks if read keys were modified since transaction start

**Best for:** Low-contention workloads

**File:** `utilities/transactions/optimistic_transaction.{h,cc}`

### Pessimistic Transaction
**Definition:** Locking-based transaction that acquires locks on read/write.

**How it works:**
1. Lock keys on access (read or write)
2. Buffer writes
3. Commit: Write WAL, release locks

**Isolation levels:**
- `READ_UNCOMMITTED`: No read locks
- `READ_COMMITTED`: Lock on read, release after read
- `REPEATABLE_READ` (default): Hold locks until commit
- `SNAPSHOT`: Use snapshots for reads

**Best for:** High-contention workloads

**File:** `utilities/transactions/pessimistic_transaction.{h,cc}`

### Deadlock Detection
**Definition:** Algorithm to detect circular lock dependencies in pessimistic transactions.

**Options:**
- Enabled: Detects and aborts one transaction to break cycle
- Disabled: Relies on lock timeouts

**Cost:** CPU overhead for lock graph traversal

---

## Column Families

### Column Family (CF)
**Definition:** Logical partition within a single DB, each with independent configuration.

**Use cases:**
- Separate LSM trees for different data types
- Different compaction strategies per CF
- Independent flush/compaction schedules

**Example:**
```cpp
DB* db;
std::vector<ColumnFamilyDescriptor> cf_descriptors = {
    {kDefaultColumnFamilyName, options},
    {"metadata", metadata_options},
    {"logs", logs_options}
};
std::vector<ColumnFamilyHandle*> handles;
DB::Open(db_options, "/path", cf_descriptors, &handles, &db);
```

**Shared resources:** WAL, version manifest, some caches

**File:** `db/column_family.{h,cc}`

---

## Advanced Features

### BlobDB
**Definition:** Large value optimization that stores values >1MB separately from keys.

**How it works:**
- Small keys stored in regular SST files
- Large values stored in separate blob files
- SST contains pointer to blob file + offset

**Benefits:**
- Reduces compaction overhead (don't rewrite large values)
- Better key locality in SSTs

**Configuration:**
```cpp
options.enable_blob_files = true;
options.min_blob_size = 1MB;
```

**File:** `db/blob/` (47 files)

### Wide Columns
**Definition:** Multi-field entities (like rows in a table) stored together.

**Format:** Key → {Column1: Value1, Column2: Value2, ...}

**Use case:** Structured data (replace JSON values with typed columns)

**Status:** Added in v7.4, evolving feature

**File:** `db/wide/` (7 files)

### TTL (Time-To-Live)
**Definition:** Automatic expiration of keys after a specified time period.

**Implementation:** Wrapper DB that encodes timestamp in value, filters on read

**Example:**
```cpp
DBWithTTL* db;
DBWithTTL::Open(options, "/path", &db, 3600); // 1 hour TTL
```

**File:** `utilities/ttl/db_ttl_impl.{h,cc}`

### Checkpoint
**Definition:** Consistent snapshot of DB exported to separate directory.

**Use case:** Backups, replication, offline analysis

**How it works:** Hard links to SST files (no copy) + current WAL

**Example:**
```cpp
Checkpoint* checkpoint;
Checkpoint::Create(db, &checkpoint);
checkpoint->CreateCheckpoint("/backup/path");
delete checkpoint;
```

**File:** `utilities/checkpoint/checkpoint_impl.{h,cc}`

### Backup Engine
**Definition:** Full backup/restore with incremental support.

**Features:**
- Incremental backups (only copy new files)
- Restore to point in time
- Backup verification

**File:** `utilities/backup/backup_engine.cc`

---

## Merge Operators

### Merge Operator
**Definition:** User-defined function to combine multiple values for the same key.

**Use case:** Counters, append-only logs, accumulation

**Built-in operators:**
- `UInt64AddOperator`: Increment counter
- `StringAppendOperator`: Concatenate strings
- `MaxOperator`: Keep maximum value

**Example:**
```cpp
db->Merge(WriteOptions(), "counter", "1");
db->Merge(WriteOptions(), "counter", "5");
db->Get(ReadOptions(), "counter", &value); // value = "6"
```

**Custom implementation:** Inherit from `MergeOperator` interface

---

## Performance & Tuning

### Stall Conditions
**Definition:** RocksDB pauses writes when system can't keep up with write rate.

**Triggers:**
- L0 file count exceeds threshold (compaction falling behind)
- MemTable count exceeds max (flush falling behind)
- Pending compaction bytes too high

**Soft stall:** Slow down writes
**Hard stall:** Block writes until compaction catches up

**Mitigation:**
- Increase background threads: `IncreaseParallelism()`
- Larger memtables: `write_buffer_size`
- More aggressive compaction triggers

### Rate Limiter
**Definition:** Throttles compaction/flush I/O to limit interference with foreground operations.

**Configuration:**
```cpp
options.rate_limiter.reset(NewGenericRateLimiter(100 * 1024 * 1024)); // 100 MB/s
```

**Purpose:** Prevent compaction from saturating disk bandwidth

### PerfContext
**Definition:** Per-operation profiling counters (block cache hits, I/O time, etc.).

**Usage:**
```cpp
SetPerfLevel(kEnableTime);
get_perf_context()->Reset();
db->Get(ReadOptions(), "key", &value);
std::cout << get_perf_context()->ToString();
```

**Overhead:** Minimal when disabled, measurable when enabled

**File:** `include/rocksdb/perf_context.h`

### Statistics
**Definition:** Global database metrics (compaction count, cache hit rate, etc.).

**Configuration:**
```cpp
options.statistics = CreateDBStatistics();
// Later:
std::cout << options.statistics->ToString();
```

**Metrics:** 100+ counters and histograms

**File:** `include/rocksdb/statistics.h` (31KB)

---

## File Types

### SST Files
**Extension:** `.sst`
**Naming:** `<number>.sst` (e.g., `000123.sst`)
**Purpose:** Sorted String Table (immutable key-value data)

### WAL Files
**Extension:** `.log`
**Naming:** `<number>.log` (e.g., `000015.log`)
**Purpose:** Write-Ahead Log (durability)

### Manifest Files
**Naming:** `MANIFEST-<number>` (e.g., `MANIFEST-000002`)
**Purpose:** LSM tree version history

### Metadata Files
- **CURRENT:** Points to active manifest file (single line: `MANIFEST-000002`)
- **IDENTITY:** Unique DB identifier (UUID)
- **LOCK:** Prevents concurrent access
- **OPTIONS-<number>:** Persisted options (for recovery/validation)
- **LOG:** RocksDB internal log (diagnostics, not WAL)

### Blob Files
**Extension:** `.blob`
**Naming:** `<number>.blob`
**Purpose:** Large value storage (BlobDB feature)

---

## Common Abbreviations

| Abbreviation | Full Term |
|-------------|-----------|
| **LSM** | Log-Structured Merge (tree) |
| **SST** | Sorted String Table |
| **WAL** | Write-Ahead Log |
| **WAF** | Write Amplification Factor |
| **RAF** | Read Amplification Factor |
| **SAF** | Space Amplification Factor |
| **CF** | Column Family |
| **L0, L1, LN** | Level 0, Level 1, Level N |
| **MVCC** | Multi-Version Concurrency Control |
| **ACID** | Atomicity, Consistency, Isolation, Durability |
| **TTL** | Time-To-Live |
| **UDI** | User-Defined Index |
| **JNI** | Java Native Interface |
| **HCC** | HyperClockCache |

---

## Code Conventions

### Status Codes
**Type:** `rocksdb::Status`

**Common codes:**
- `Status::OK()`: Success
- `Status::NotFound()`: Key doesn't exist
- `Status::Corruption()`: Data corruption detected
- `Status::IOError()`: I/O error
- `Status::InvalidArgument()`: Bad parameter

**Usage:**
```cpp
Status s = db->Get(ReadOptions(), "key", &value);
if (!s.ok()) {
    if (s.IsNotFound()) {
        // Handle missing key
    } else {
        // Handle error
    }
}
```

### Slice
**Definition:** Lightweight reference to external byte array (avoids copying).

**Structure:**
```cpp
class Slice {
    const char* data_;
    size_t size_;
};
```

**Usage:**
```cpp
Slice key("mykey");
db->Put(WriteOptions(), key, "value");
```

**Advantage:** No heap allocation for temporary strings

---

## Design Pattern Vocabulary

### Factory Pattern
**Usage:** Creating objects with pluggable implementations

**Examples:**
- `TableFactory`: Choose SST format (BlockBased, Plain, Cuckoo)
- `MemTableRepFactory`: Choose MemTable structure (SkipList, Hash, Vector)
- `FilterPolicy`: Choose bloom filter configuration

### Strategy Pattern
**Usage:** Swappable algorithms

**Examples:**
- `CompactionPicker`: Choose compaction files (Level, Universal, FIFO)
- `Comparator`: Custom key ordering
- `MergeOperator`: Custom value merging

### Observer Pattern
**Usage:** Event notifications

**Example:** `EventListener` interface with callbacks:
- `OnCompactionBegin()`, `OnCompactionCompleted()`
- `OnFlushBegin()`, `OnFlushCompleted()`
- `OnTableFileCreated()`, `OnTableFileDeleted()`

### Iterator Pattern
**Usage:** Traversing collections

**Example:** 20+ iterator implementations for different data sources

---

## References

**Foundational Papers:**
- LSM Tree: "The Log-Structured Merge-Tree (LSM-Tree)" (O'Neil et al., 1996)
- LevelDB design: https://github.com/google/leveldb/blob/main/doc/impl.md
- RocksDB wiki: https://github.com/facebook/rocksdb/wiki

**Key Files for Terminology:**
- `include/rocksdb/options.h` (excellent inline documentation)
- `include/rocksdb/db.h` (API contracts)
- `db/dbformat.h` (internal format specifications)

---

**Next:** Dive into blog series for deep technical explanations of these concepts in action.
