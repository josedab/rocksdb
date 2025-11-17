# Understanding RocksDB: Architecture and Core Concepts

**Part 1 of the RocksDB Deep Dive Series**

**Author:** Technical Analysis Team
**Date:** November 17, 2025
**Based on Commit:** [`f6c9c3bf`](https://github.com/facebook/rocksdb/tree/f6c9c3bf1cf05096e8ff8c03ded60c1e199edbb7)
**Reading Time:** ~20 minutes

---

## What You'll Learn

By the end of this post, you'll understand:
- Why LSM trees exist and what problems they solve
- How RocksDB's architecture differs from traditional B-tree databases
- The journey of a write from API call to persistent storage
- The journey of a read through multiple data structures
- The fundamental trade-offs in RocksDB's design

---

## Introduction: Why Another Database?

In 2012, Facebook faced a problem: they needed a storage engine that could handle **billions of writes per day** on Flash/SSD hardware while maintaining **terabyte-scale databases**. Traditional B-tree databases like MySQL's InnoDB performed well for reads but suffered from random I/O patterns on writes.

The solution? **RocksDB** - a fork of Google's LevelDB, re-architected for modern hardware and massive scale.

### The Flash Storage Revolution

**Traditional spinning disks** had predictable performance:
- Sequential I/O: ~100 MB/s
- Random I/O: ~100 IOPS (due to seek time)
- **100× penalty for random access**

**SSDs changed the game:**
- Sequential I/O: ~3000 MB/s
- Random I/O: ~100,000 IOPS
- **Only ~3× penalty for random access**

Yet B-trees still suffered because they performed **in-place updates**, causing write amplification and SSD wear-out.

**RocksDB's insight:** What if we **never update data in-place**? What if writes were always sequential?

Enter the **Log-Structured Merge (LSM) tree**.

---

## The LSM Tree: Write-Optimized Storage

### The Core Idea

Instead of updating data in-place (like a B-tree), an LSM tree:

1. **Appends writes** to an in-memory buffer (MemTable)
2. **Flushes** full buffers to disk as sorted, immutable files (SSTs)
3. **Merges** files in the background (compaction) to bound read cost

### Visual Overview

```
Write Path:                              Read Path:
User Write                               User Read
    ↓                                        ↓
WAL (durability)                        MemTable (check first)
    ↓                                        ↓
MemTable (in-memory, mutable)           Immutable MemTables
    ↓ (when full)                            ↓
Immutable MemTable                      L0 (newest files)
    ↓ (background flush)                     ↓
L0: [SST] [SST] [SST] [SST]            L1 (compacted, non-overlapping)
    ↓ (compaction)                           ↓
L1: [SST1] [SST2] [SST3]               L2, L3, ..., LN
    ↓ (compaction)                           ↓
L2: [SST1] [SST2] ... [SST10]          (merge results)
    ↓ (compaction)                           ↓
L3+: Larger levels (~10× each)         Return value or NotFound
```

### Why This Works

**For writes:**
- ✅ All writes go to memory first (fast)
- ✅ Disk writes are sequential (SST files written once)
- ✅ No read-modify-write cycles

**For reads:**
- ⚠️ Must check multiple locations (MemTable, L0, L1, ...)
- ✅ Bloom filters reduce unnecessary disk I/O
- ✅ Block cache caches frequently accessed data

**The Trade-off:** Fast writes at the cost of read amplification (mitigated by caching and filtering).

---

## RocksDB Architecture: A 30,000-Foot View

### Component Hierarchy

```
┌─────────────────────────────────────────────────────────────┐
│  Public API Layer (include/rocksdb/db.h)                   │
│  - DB::Open(), Get(), Put(), Delete(), NewIterator()        │
└─────────────────────────────────────────────────────────────┘
                           ↓
┌─────────────────────────────────────────────────────────────┐
│  DBImpl (db/db_impl/db_impl.h) - Core Orchestration        │
│  - Coordinates writes, reads, compaction, flush             │
│  - Manages LSM tree state via VersionSet                    │
└─────────────────────────────────────────────────────────────┘
       ↓                    ↓                    ↓
┌──────────────┐   ┌──────────────────┐   ┌────────────────┐
│ Write Path   │   │ Read Path        │   │ Background     │
│              │   │                  │   │ Processing     │
│ WriteThread  │   │ DBIter           │   │ Compaction     │
│ WAL          │   │ MemTable         │   │ Flush          │
│ MemTable     │   │ SuperVersion     │   │ Version Mgmt   │
└──────────────┘   └──────────────────┘   └────────────────┘
       ↓                    ↓                    ↓
┌─────────────────────────────────────────────────────────────┐
│  Storage Layer                                              │
│  - MemTable: In-memory (skiplist-based, 64-256MB)          │
│  - SST Files: On-disk sorted tables (block-based format)    │
│  - WAL: Write-ahead log for crash recovery                 │
│  - Manifest: LSM tree version history                       │
└─────────────────────────────────────────────────────────────┘
       ↓                    ↓                    ↓
┌─────────────────────────────────────────────────────────────┐
│  Infrastructure                                             │
│  - BlockCache: Decompressed block caching                   │
│  - Env/FileSystem: I/O abstraction (POSIX, Windows)        │
│  - ThreadPool: Background job execution                     │
└─────────────────────────────────────────────────────────────┘
```

### Key Design Principles

1. **Immutability:** Once written, SST files never change (enables concurrent reads without locking)
2. **Sequential I/O:** All writes are append-only (optimizes for SSDs)
3. **Configurable Trade-offs:** 2000+ options to tune WAF/RAF/SAF balance
4. **Multi-threaded:** Parallel compactions, writes, and reads
5. **Pluggable Components:** Factories for MemTable, SST format, compression, caching

---

## The Write Path: From API to Persistent Storage

Let's trace a simple write operation through the system.

### Code Example

```cpp
// User code
rocksdb::DB* db;
rocksdb::Options options;
options.create_if_missing = true;
rocksdb::Status s = rocksdb::DB::Open(options, "/tmp/testdb", &db);

// Simple write
s = db->Put(rocksdb::WriteOptions(), "mykey", "myvalue");
```

**Source:** [`examples/simple_example.cc`](https://github.com/facebook/rocksdb/blob/f6c9c3bf1cf05096e8ff8c03ded60c1e199edbb7/examples/simple_example.cc#L23-L32)

### Step-by-Step Execution

#### 1. Entry Point: [`DB::Put()`](https://github.com/facebook/rocksdb/blob/f6c9c3bf1cf05096e8ff8c03ded60c1e199edbb7/include/rocksdb/db.h#L379)

```cpp
// include/rocksdb/db.h:379
virtual Status Put(const WriteOptions& options,
                   ColumnFamilyHandle* column_family,
                   const Slice& key,
                   const Slice& value) = 0;
```

This is a thin wrapper that creates a `WriteBatch` internally and calls `Write()`.

#### 2. [`DBImpl::Write()`](https://github.com/facebook/rocksdb/blob/f6c9c3bf1cf05096e8ff8c03ded60c1e199edbb7/db/db_impl/db_impl_write.cc#L290) - Write Coordination

**Location:** `db/db_impl/db_impl_write.cc:290`

**Key responsibilities:**
1. **Validate:** Check database is not read-only, shutting down, etc.
2. **Sequence number assignment:** Atomically assign increasing sequence number
3. **WriteThread coordination:** Join write group (batch multiple writes together)
4. **WAL write:** Append to write-ahead log
5. **MemTable insert:** Write to in-memory buffer
6. **Completion:** Signal waiting threads

**Critical code path:**

```cpp
// Simplified from db_impl_write.cc
Status DBImpl::Write(const WriteOptions& write_options, WriteBatch* batch) {
  WriteThread::Writer w;
  // ... setup writer state ...

  // Join write group (may wait)
  write_thread_.JoinBatchGroup(&w);

  if (w.state == WriteThread::STATE_GROUP_LEADER) {
    // I'm the leader - write WAL for entire group
    WriteToWAL(write_group, &log_writer);

    // Parallel memtable writes
    for (auto& writer : write_group) {
      InsertIntoMemTable(writer.batch);
    }

    // Signal followers
    write_thread_.ExitAsBatchGroupLeader();
  } else {
    // I'm a follower - wait for leader
    write_thread_.AwaitState(&w, WriteThread::STATE_COMPLETED);
  }

  return w.status;
}
```

**Source:** Simplified from [`db/db_impl/db_impl_write.cc`](https://github.com/facebook/rocksdb/blob/f6c9c3bf1cf05096e8ff8c03ded60c1e199edbb7/db/db_impl/db_impl_write.cc#L290-L600)

#### 3. [`WriteThread`](https://github.com/facebook/rocksdb/blob/f6c9c3bf1cf05096e8ff8c03ded60c1e199edbb7/db/write_thread.h#L110) - Parallel Write Batching

**Location:** `db/write_thread.h:110`

**Optimization:** Instead of serializing all writes, RocksDB batches concurrent writes:

```
Time ───────────────────→

Without batching:
Write1 → Write2 → Write3 → Write4 (each waits for WAL sync)

With batching:
[Write1, Write2, Write3, Write4] → Single WAL sync
    ↓ (parallel memtable inserts)
[Insert1] [Insert2] [Insert3] [Insert4] (concurrent)
```

**Why this matters:**
- **WAL sync is expensive** (fsync syscall)
- Batching amortizes sync cost across multiple writes
- **10-100× throughput improvement** for concurrent workloads

**Implementation detail:** Lock-free skiplist in MemTable enables concurrent inserts without contention.

#### 4. [WAL Writer](https://github.com/facebook/rocksdb/blob/f6c9c3bf1cf05096e8ff8c03ded60c1e199edbb7/db/log_writer.h#L44) - Durability Guarantee

**Location:** `db/log_writer.h:44`

**Format** (from `db/log_format.h`):

```
Record Format:
┌─────────┬──────┬──────┬─────────────────┐
│ CRC (4B)│ Size │ Type │ Payload         │
│         │ (2B) │ (1B) │ (variable)      │
└─────────┴──────┴──────┴─────────────────┘

Type values:
  kFullType = 1     // Complete record
  kFirstType = 2    // First fragment (record spans blocks)
  kMiddleType = 3   // Middle fragment
  kLastType = 4     // Last fragment
```

**Why fragments?** WAL uses 32KB blocks. Large writes (>32KB) are split across multiple blocks.

**Crash recovery:** On DB open, replay WAL records to reconstruct MemTable state.

#### 5. [MemTable Insert](https://github.com/facebook/rocksdb/blob/f6c9c3bf1cf05096e8ff8c03ded60c1e199edbb7/memtable/memtable.h#L176) - In-Memory Buffer

**Location:** `memtable/memtable.h:176`

**Default structure:** Lock-free skiplist (from `memtable/skiplist.h`)

**Why skiplist?**
- ✅ O(log N) insert and search (like balanced tree)
- ✅ Lock-free concurrent inserts (no mutex)
- ✅ No rebalancing overhead (unlike AVL/Red-Black trees)
- ✅ Cache-friendly (sequential node allocation via Arena)

**Internal key format:**

```
User Key + SequenceNumber (7 bytes) + ValueType (1 byte)
   ↑              ↑                           ↑
"mykey"      12345678901                  kTypeValue

Encoding: [userkey] [seqno BE] [type]
```

**Why store sequence number?**
- Enables MVCC (Multi-Version Concurrency Control)
- Multiple versions of same key can coexist
- Snapshots capture sequence number for consistent reads

**Memory budget:** When MemTable exceeds `write_buffer_size` (default: 64MB), it becomes **immutable** and a new active MemTable is created.

---

## The Read Path: Finding a Needle in a Haystack

Now let's trace a read operation.

### Code Example

```cpp
std::string value;
rocksdb::Status s = db->Get(rocksdb::ReadOptions(), "mykey", &value);
if (s.ok()) {
    std::cout << "Found: " << value << "\n";
} else if (s.IsNotFound()) {
    std::cout << "Key not found\n";
}
```

**Source:** [`examples/simple_example.cc`](https://github.com/facebook/rocksdb/blob/f6c9c3bf1cf05096e8ff8c03ded60c1e199edbb7/examples/simple_example.cc#L47-L54)

### Step-by-Step Execution

#### 1. [SuperVersion](https://github.com/facebook/rocksdb/blob/f6c9c3bf1cf05096e8ff8c03ded60c1e199edbb7/db/column_family.h#L520) - Consistent Snapshot

**Location:** `db/column_family.h:520`

**Problem:** While we're reading, compaction might delete files we need.

**Solution:** SuperVersion is a **reference-counted snapshot** combining:
- Current active MemTable
- List of immutable MemTables
- Current Version (list of SST files at each level)

**Atomicity:** Grab SuperVersion at start of read → guaranteed consistent view even if compaction runs.

```cpp
// Simplified from db_impl_read.cc
Status DBImpl::Get(const ReadOptions& options, const Slice& key,
                   std::string* value) {
  // Grab consistent snapshot
  SuperVersion* sv = GetAndRefSuperVersion();

  // Search order: MemTable → Imm MemTables → SSTs
  Status s = sv->mem->Get(key, value);
  if (s.ok() || !s.IsNotFound()) {
    ReturnAndCleanupSuperVersion(sv);
    return s;
  }

  // Check immutable memtables
  for (auto* imm : sv->imm) {
    s = imm->Get(key, value);
    if (s.ok() || !s.IsNotFound()) break;
  }

  if (!s.IsNotFound()) {
    ReturnAndCleanupSuperVersion(sv);
    return s;
  }

  // Check SST files (via Version)
  s = sv->current->Get(options, key, value);

  ReturnAndCleanupSuperVersion(sv);
  return s;
}
```

**Source:** Simplified from [`db/db_impl/db_impl_read.cc`](https://github.com/facebook/rocksdb/blob/f6c9c3bf1cf05096e8ff8c03ded60c1e199edbb7/db/db_impl/db_impl.cc#L1300-L1400)

#### 2. MemTable Lookup - In-Memory Search

**Fast path:** Newest data is in MemTable (in-memory).

**Skiplist search:** O(log N) binary search through skiplist levels.

**Key comparison:** Uses configured Comparator (default: bytewise lexicographic).

#### 3. [SST File Lookup](https://github.com/facebook/rocksdb/blob/f6c9c3bf1cf05096e8ff8c03ded60c1e199edbb7/db/version_set.cc#L1650) - Version::Get()

**Location:** `db/version_set.cc:1650`

**Search strategy:**

```cpp
// Simplified algorithm
Status Version::Get(const ReadOptions& options, const Slice& key,
                    std::string* value) {
  // L0: Files may overlap, must check all
  for (auto& file : files_[0]) {
    if (KeyMayExist(file, key)) {  // Bloom filter check
      Status s = file->Get(key, value);
      if (s.ok() || !s.IsNotFound()) return s;
    }
  }

  // L1+: Files are non-overlapping, binary search
  for (int level = 1; level < num_levels_; level++) {
    FileMetaData* file = FindFile(level, key);  // Binary search
    if (file && KeyMayExist(file, key)) {
      Status s = file->Get(key, value);
      if (s.ok() || !s.IsNotFound()) return s;
    }
  }

  return Status::NotFound();
}
```

**Optimizations:**
1. **Bloom filter check** before disk I/O (99% false positive filtering)
2. **Block cache** lookup before decompression
3. **Prefetching** for sequential access patterns
4. **Binary search** in L1+ (files are non-overlapping)

#### 4. [Block-Based Table Read](https://github.com/facebook/rocksdb/blob/f6c9c3bf1cf05096e8ff8c03ded60c1e199edbb7/table/block_based/block_based_table_reader.cc#L850) - SST File Format

**Location:** `table/block_based/block_based_table_reader.cc:850`

**SST File Structure:**

```
┌───────────────────────────────────────┐
│  Data Block 0 (compressed)            │  ← Sorted KV pairs
│  [restart_point_0]                    │
│  [restart_point_1]                    │
├───────────────────────────────────────┤
│  Data Block 1 (compressed)            │
├───────────────────────────────────────┤
│  ...                                  │
├───────────────────────────────────────┤
│  Data Block N (compressed)            │
├───────────────────────────────────────┤
│  Index Block                          │  ← Maps key range → block offset
│  (key_range → block_offset)           │
├───────────────────────────────────────┤
│  Filter Block (Bloom filter)          │  ← Existence check
├───────────────────────────────────────┤
│  Meta Block (properties)              │  ← File metadata
│  - Num entries                        │
│  - Compression type                   │
│  - Smallest/largest key               │
├───────────────────────────────────────┤
│  Meta Index Block                     │  ← Points to meta blocks
├───────────────────────────────────────┤
│  Footer (48 bytes fixed)              │  ← Magic, checksum, offsets
└───────────────────────────────────────┘
```

**Read algorithm:**

```cpp
// Simplified
Status BlockBasedTable::Get(const ReadOptions& options, const Slice& key,
                             GetContext* get_context) {
  // 1. Check bloom filter (avoid I/O if key doesn't exist)
  if (filter_block && !filter_block->KeyMayMatch(key)) {
    return Status::NotFound();
  }

  // 2. Index lookup: Find which data block contains key
  IndexBlockIter iiter;
  index_reader_->NewIterator(&iiter);
  iiter.Seek(key);
  BlockHandle handle = iiter.value();  // block offset + size

  // 3. Read data block (check cache first)
  Block* block = block_cache_.Lookup(handle);
  if (!block) {
    // Cache miss - read from disk
    block = ReadBlock(handle);
    Decompress(block);  // LZ4/Zstd decompression
    block_cache_.Insert(handle, block);
  }

  // 4. Binary search within block
  BlockIter biter(block);
  biter.Seek(key);
  if (biter.Valid() && biter.key() == key) {
    *value = biter.value();
    return Status::OK();
  }

  return Status::NotFound();
}
```

**Performance impact:**
- **Bloom filter:** Reduces I/O by 10-100× for non-existent keys
- **Block cache:** Reduces I/O by 80-99% for hot data (with sufficient cache size)
- **Compression:** Reduces I/O bandwidth by 2-5× (Zstd/LZ4)

---

## Background Processing: The Invisible Workers

While reads and writes happen in the foreground, RocksDB's background threads are constantly working.

### 1. Flush Job - MemTable to L0

**Trigger:** MemTable size exceeds `write_buffer_size` (default: 64MB)

**Process:**
1. Make current MemTable **immutable**
2. Create new active MemTable (writes continue)
3. Background thread picks up immutable MemTable
4. Sort and write to SST file in L0
5. Update Version (add new file, remove old MemTable)
6. Delete WAL segments no longer needed

**Code:** [`db/flush_job.cc`](https://github.com/facebook/rocksdb/blob/f6c9c3bf1cf05096e8ff8c03ded60c1e199edbb7/db/flush_job.cc#L280)

### 2. Compaction - Merging SST Files

**Trigger:**
- L0 exceeds `level0_file_num_compaction_trigger` files (default: 4)
- Level size exceeds target (L1: 256MB default, L2: 2.5GB, L3: 25GB, etc.)

**Process (Level Compaction):**
1. **Pick files:** Select overlapping files from Level N and N+1
2. **Merge:** Create MergingIterator over input files (sorted merge)
3. **Apply filters:** CompactionFilter, delete tombstones, merge operators
4. **Write output:** Create new SST files in Level N+1
5. **Update Version:** Atomic swap (remove inputs, add outputs)
6. **Cleanup:** Delete input files (after readers finish)

**Code:** [`db/compaction/compaction_job.cc`](https://github.com/facebook/rocksdb/blob/f6c9c3bf1cf05096e8ff8c03ded60c1e199edbb7/db/compaction/compaction_job.cc#L600)

**Example:**

```
Before Compaction:
L1: [File1: a-e] [File2: f-m] [File3: n-z]
L2: [File4: a-c] [File5: d-f] [File6: g-j] [File7: k-o] [File8: p-z]

Compaction: Merge File1 (L1) + File4 + File5 (L2)

After Compaction:
L1: [File2: f-m] [File3: n-z]
L2: [File9: a-f] [File6: g-j] [File7: k-o] [File8: p-z]
                  ↑ merged result
```

**Why compaction is critical:**
- ✅ Reduces read amplification (fewer files to check)
- ✅ Reclaims space (removes deleted keys, old versions)
- ✅ Applies merge operators (e.g., counter accumulation)
- ⚠️ Consumes I/O bandwidth (write amplification)

### 3. Version Management - LSM State Machine

**Problem:** How do we safely modify the LSM tree while reads are happening?

**Solution:** Immutable versions with reference counting.

**Key classes:**
- [`Version`](https://github.com/facebook/rocksdb/blob/f6c9c3bf1cf05096e8ff8c03ded60c1e199edbb7/db/version_set.h#L780): Snapshot of LSM tree (list of files per level)
- [`VersionEdit`](https://github.com/facebook/rocksdb/blob/f6c9c3bf1cf05096e8ff8c03ded60c1e199edbb7/db/version_edit.h#L200): Atomic change (add/delete files)
- [`VersionSet`](https://github.com/facebook/rocksdb/blob/f6c9c3bf1cf05096e8ff8c03ded60c1e199edbb7/db/version_set.h#L850): Manages all versions

**Lifecycle:**

```
Version 1 (files: {L0: [1,2], L1: [3,4,5]})
    ↓ Compaction completes
VersionEdit: DeleteFile(L0, 1), DeleteFile(L0, 2), AddFile(L1, 6)
    ↓ Apply edit
Version 2 (files: {L0: [], L1: [3,4,5,6]})
    ↓
Version 1 ref count → 0 → Delete old files
```

**Persistence:** All VersionEdits written to **MANIFEST** file (log of LSM changes).

**Recovery:** On DB open, replay MANIFEST to reconstruct current Version.

---

## Design Trade-offs: What Are We Optimizing For?

Every architectural decision involves trade-offs. Let's examine RocksDB's choices.

### 1. Write Amplification vs. Read Amplification

**LSM trees write data multiple times** (during compaction):

```
User writes 1GB → Over time, written 10-30GB to disk = 10-30× WAF
```

**Why accept high WAF?**
- Writes are sequential → SSD-friendly
- Reads would be slower with in-place updates (B-tree random I/O)
- Compaction can be throttled to limit impact

**Alternative (B-tree):** 1× WAF (in-place updates) but random I/O kills SSD performance.

**RocksDB's choice:** Accept 10-30× WAF for 5-10× faster writes (sequential I/O).

### 2. Memory vs. Disk I/O

**RocksDB uses memory aggressively:**
- MemTable: 64-256MB per column family
- Block cache: 512MB - 8GB typical
- Table cache: 10-100MB (file handles)
- Bloom filters: 1-10MB per GB of data

**Total:** 1-10GB memory for terabyte-scale databases

**Why?**
- Caching avoids 80-99% of disk I/O
- Bloom filters avoid 90-99% of I/O for non-existent keys
- Memory is cheap compared to SSD latency

**Trade-off:** Higher memory footprint vs. lower disk I/O

### 3. Compaction Strategy: Level vs. Universal vs. FIFO

**Level Compaction (Default):**
- ✅ Bounded read amplification (O(log N) levels)
- ✅ Predictable space usage
- ⚠️ Higher write amplification (~10-30×)

**Best for:** General-purpose, random access patterns

---

**Universal Compaction:**
- ✅ Lower write amplification (~5-15×)
- ⚠️ Higher read amplification (more files to check)
- ⚠️ Space spikes during compaction

**Best for:** Write-heavy workloads, append-mostly patterns

---

**FIFO Compaction:**
- ✅ Minimal write amplification (1×)
- ⚠️ No space reclamation (deleted keys remain)
- ⚠️ Only suitable for TTL workloads

**Best for:** Time-series data, logs, caching

---

**RocksDB's philosophy:** Let users choose via configuration (no one-size-fits-all).

### 4. Configurability vs. Simplicity

**RocksDB has 2000+ configuration options.**

**Pros:**
- ✅ Fine-grained tuning for specific workloads
- ✅ Flexibility (caching vs. time-series vs. transactional)

**Cons:**
- ⚠️ Steep learning curve
- ⚠️ Easy to misconfigure
- ⚠️ Documentation challenges

**Mitigation:**
- Sensible defaults (`Options::OptimizeLevelStyleCompaction()`)
- Performance advisor tool (`tools/advisor/`)
- Extensive wiki documentation

---

## Practical Implications

### When to Use RocksDB

**✅ Excellent fit:**
- Write-heavy workloads (logging, time-series, messaging)
- Large datasets (terabytes) on SSDs
- Embedded databases (in-process, no network)
- Need for ACID transactions
- Require compression (2-5× space savings)

**⚠️ Consider alternatives:**
- Pure in-memory needs (use Redis, Memcached)
- Analytical queries (use column stores like ClickHouse)
- Strong consistency across nodes (use CockroachDB, TiDB)
- Simple key-value with no tuning (use LMDB, BoltDB)

### Real-World Deployments

**Meta (Facebook):**
- Powers MyRocks (MySQL storage engine)
- Billions of queries per day
- Petabyte-scale deployments

**LinkedIn:**
- Messaging infrastructure
- 100+ TB production databases

**Netflix:**
- User profiles and recommendations
- Distributed caching layer

---

## Key Takeaways

1. **LSM trees trade write amplification for sequential I/O** - perfect for SSDs
2. **Writes go through MemTable → WAL → SST** - fast and durable
3. **Reads check MemTable → Immutable MemTables → L0 → L1+** - cached and filtered
4. **Background compaction is critical** - merges files, bounds read cost
5. **Version management enables lock-free reads** - immutable snapshots
6. **Trade-offs are configurable** - 2000+ options for tuning

---

## What's Next?

In **Part 2: Deep Dive into LSM-Tree Implementation**, we'll explore:
- How compaction strategies work in detail (Level, Universal, FIFO)
- Write amplification calculations and tuning
- Bloom filter implementation and configuration
- Block cache eviction policies (LRU vs. HyperClockCache)
- Subcompaction and parallelism

---

## Further Reading

**RocksDB Wiki:**
- [Basic Operations](https://github.com/facebook/rocksdb/wiki/Basic-Operations)
- [Compaction](https://github.com/facebook/rocksdb/wiki/Compaction)
- [Block Cache](https://github.com/facebook/rocksdb/wiki/Block-Cache)

**Foundational Papers:**
- "The Log-Structured Merge-Tree (LSM-Tree)" - O'Neil et al., 1996
- "LevelDB Implementation Notes" - Google

**Source Code Starting Points:**
- [`include/rocksdb/db.h`](https://github.com/facebook/rocksdb/blob/f6c9c3bf/include/rocksdb/db.h) - Public API
- [`db/db_impl/db_impl.h`](https://github.com/facebook/rocksdb/blob/f6c9c3bf/db/db_impl/db_impl.h) - Core implementation
- [`examples/`](https://github.com/facebook/rocksdb/tree/f6c9c3bf/examples) - 15 working examples

---

**Comments?** Found this helpful? Have questions about specific components? Let me know what you'd like to see in future posts!

---

**Series Navigation:**
- **Part 1: Architecture and Core Concepts** ← You are here
- Part 2: Deep Dive into LSM-Tree Implementation
- Part 3: Patterns and Practices in RocksDB
- Part 4: Extending and Integrating RocksDB
- Part 5: Performance Analysis and Optimization
- Part 6: Transaction System Deep Dive
- Part 7: Future Directions and Modern Features
