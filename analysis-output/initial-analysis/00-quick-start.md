# RocksDB Codebase Analysis: Quick Start Guide

**Analysis Date:** 2025-11-17
**Commit SHA:** `f6c9c3bf1cf05096e8ff8c03ded60c1e199edbb7`
**Version:** 10.9.0 (development branch)
**Repository:** https://github.com/facebook/rocksdb

---

## Executive Summary

**RocksDB** is a production-grade, embeddable **Log-Structured Merge (LSM) tree** key-value storage engine developed by Meta (Facebook). Originally forked from Google's LevelDB in 2012, it has evolved into a high-performance database optimized for Flash/SSD storage with terabyte-scale capabilities.

### At a Glance

| Metric | Value |
|--------|-------|
| **Total Lines of Code** | ~741,111 LOC |
| **C++ Source Files (.cc)** | ~560K LOC |
| **Header Files (.h)** | ~181K LOC |
| **Number of Files** | 1,325 C++ files |
| **Test Files** | 229 test files |
| **Programming Language** | C++20 (GCC ≥11, Clang ≥10, MSVC ≥2019) |
| **License** | Dual: GPLv2 and Apache 2.0 |
| **Primary Maintainer** | Meta (Facebook) |
| **First Release** | 2012 (based on LevelDB 2011) |
| **Latest Stable** | 10.8.0 (October 2025) |

---

## What is RocksDB?

RocksDB is a **persistent key-value store** optimized for:
- **Write-heavy workloads** (high throughput writes)
- **Flash/SSD storage** (leverages sequential I/O patterns)
- **Multi-threaded operation** (concurrent reads/writes/compactions)
- **Terabyte-scale databases** (production deployments at Meta, LinkedIn, Netflix, etc.)
- **Configurable trade-offs** between Write/Read/Space amplification

### Core Design Pattern: LSM Tree

```
Write Path:
  User Write → MemTable (in-memory) → Write-Ahead Log (durability)
       ↓ (when full)
  Immutable MemTable → Background Flush → SST Files (Level 0)
       ↓ (periodic compaction)
  Level 0 → Level 1 → Level 2 → ... → Level N
  (each level ~10× larger, sorted & merged)

Read Path:
  User Read → MemTable → Immutable MemTables → L0 → L1 → ... → LN
  (with bloom filters, block cache, and binary search)
```

---

## Key Characteristics

### 1. **Write Optimization**
- **Sequential writes only** (no in-place updates)
- **Batched writes** for improved throughput
- **Write-Ahead Log (WAL)** for durability
- **Parallel memtable writes** (lock-free skiplist)
- **Multi-threaded compactions** (background merging)

### 2. **Read Performance**
- **Bloom filters** (probabilistic existence checks, reduce I/O)
- **Block cache** (LRU or HyperClockCache, default since v10.7)
- **Multi-level indexing** within SST files
- **Snapshots** for consistent point-in-time reads
- **Iterators** for efficient range scans

### 3. **Flexibility & Extensibility**
- **70+ factory patterns** for pluggable components
- **3 compaction strategies**: Level (default), Universal, FIFO
- **Multiple SST formats**: BlockBased (primary), Plain, Cuckoo, Adaptive
- **Custom merge operators, comparators, compaction filters**
- **Column families** for logical partitioning

### 4. **Advanced Features**
- **ACID Transactions** (Optimistic & Pessimistic isolation)
- **BlobDB** for large values (>1MB optimization)
- **Backup & Checkpoint** for point-in-time recovery
- **TTL support** for time-based expiration
- **Secondary instances** (follower replicas)
- **Wide columns** (multi-field entities, v7.4+)

---

## Architecture Overview

### Major Components

| Component | Responsibility | LOC | Key Files |
|-----------|---------------|-----|-----------|
| **DB Layer** | API implementation, write coordination | ~90K | `db/db_impl/db_impl.{h,cc}` |
| **MemTable** | In-memory write buffer (skiplist-based) | ~15K | `memtable/memtable.h` |
| **Compaction** | Background file merging & leveling | ~33 files | `db/compaction/compaction_job.cc` |
| **SST Format** | Sorted String Table on-disk format | ~128 files | `table/block_based/` |
| **Version Control** | LSM state machine (snapshot mgmt) | ~12K | `db/version_set.{h,cc}` |
| **WAL** | Write-Ahead Log (durability) | ~6 files | `db/log_{writer,reader}.{h,cc}` |
| **Cache** | Block caching (HyperClockCache/LRU) | ~34 files | `cache/clock_cache.h` |
| **Utilities** | Transactions, backups, TTL, etc. | ~22 dirs | `utilities/transactions/` |

### Directory Structure (High-Level)

```
rocksdb/
├── db/                    # Core database engine (207K LOC, 303 files)
│   ├── db_impl/          # Main DB implementation (9 files)
│   ├── compaction/       # Compaction orchestration (33 files)
│   ├── blob/             # Large value separation (47 files)
│   └── [version, log, memtable management]
├── table/                # SST file formats (128 files)
│   ├── block_based/      # Default block-based table (15 files)
│   └── [plain, cuckoo, adaptive formats]
├── cache/                # Block caching implementations (34 files)
├── memtable/             # In-memory data structures (15 files)
├── utilities/            # Optional features (22 subdirectories)
│   ├── transactions/     # ACID transactions
│   ├── backup/           # Backup engine
│   └── [ttl, blob_db, checkpoint, etc.]
├── include/rocksdb/      # Public API (78 header files)
├── examples/             # Working code examples (15 files)
├── tools/                # Admin tools (db_bench, ldb, sst_dump)
└── [env, file, monitoring, util, etc.]
```

---

## Design Patterns Employed

### 1. **Factory Pattern** (70+ implementations)
- `TableFactory` → BlockBased, Plain, Cuckoo formats
- `MemTableRepFactory` → SkipList, HashSkipList, Vector representations
- `CacheFactory` → LRU, HyperClockCache, Tiered caching
- `CompactionFilterFactory` → User-defined compaction filters

### 2. **Strategy Pattern**
- `CompactionPicker` variants (Level, Universal, FIFO strategies)
- `FilterPolicy` (Bloom filter variants)
- `MergeOperator` (custom value merging logic)

### 3. **Iterator Pattern** (20+ implementations)
- `DBIter`, `MergingIterator`, `TwoLevelIterator`, etc.
- Unified interface for traversing different data sources

### 4. **Observer Pattern**
- `EventListener` with 35KB of callback documentation
- Notifications for compaction, flush, file creation events

### 5. **Plugin/Customizable Pattern**
- `Customizable` base class + `ObjectRegistry`
- String-based component instantiation
- Shared library plugin loading

---

## Read This First: Key Entry Points

### For Understanding the Architecture
1. **README.md** - Project overview
2. **include/rocksdb/db.h** (114KB) - Public API
3. **db/db_impl/db_impl.h** - Main implementation
4. **db/version_set.h** (1863 LOC) - LSM state machine
5. **table/block_based/block_based_table_reader.h** - SST format

### For Understanding Compaction
1. **db/compaction/compaction_job.h** - Compaction orchestration
2. **db/compaction/compaction_picker.h** - Strategy selection
3. **db/compaction/compaction_iterator.h** - Merge logic

### For Understanding Transactions
1. **utilities/transactions/pessimistic_transaction.h**
2. **utilities/transactions/optimistic_transaction.h**

### For Performance Tuning
1. **include/rocksdb/options.h** (136KB) - All configuration options
2. **include/rocksdb/statistics.h** (31KB) - Metrics collection
3. **include/rocksdb/perf_context.h** (14KB) - Per-operation profiling

---

## Technology Stack

### Core Dependencies (Minimal)
- **C++ Standard Library** (C++20 required)
- **No external dependencies** for basic functionality

### Optional Dependencies
- **Compression:** LZ4, Zstd, Snappy, Gzip, Bzip2
- **Memory:** jemalloc (high-performance allocator)
- **Testing:** Google Test (gtest, bundled)
- **Benchmarking:** gflags
- **Async I/O:** liburing (Linux)

### Build Systems Supported
- **CMake** (primary, cross-platform)
- **Make** (Unix/Linux)
- **Buck** (Meta internal)
- **MSBuild** (Windows)

### Language Bindings
- **C API** (`include/rocksdb/c.h`, 168KB)
- **Java (JNI)** (official)
- **Python, Go, Node.js** (community-maintained)

---

## Testing Infrastructure

### Test Coverage
- **229 test files** across the codebase
- **Categories:**
  - Unit tests (component-specific)
  - Integration tests (db_basic_test, db_compaction_test, etc.)
  - Stress tests (db_stress_tool, 400K LOC)
  - Fuzzing tests (fuzz/ directory)
  - Corruption injection tests (fault_injection_fs.h)

### Key Test Files
- `db/db_basic_test.cc` - Core operations
- `db/db_compaction_test.cc` - Compaction strategies
- `db/db_encryption_test.cc` - Encryption with recovery
- `utilities/transactions/transaction_test.cc` - ACID guarantees

### Benchmarking
- **db_bench** - Comprehensive workload simulator
- **cache_bench** - Cache performance testing
- **Examples:** 15 working code samples in `/examples/`

---

## Recent Evolution (v10.7-10.8)

### Major Changes (Last 3 Months)
1. **HyperClockCache now default** (v10.7) - Better scalability than LRUCache
2. **C++20 required** (v10.7) - Modern C++ features enabled
3. **MultiScan async I/O** (v10.7) - Non-blocking range scans
4. **Resumable OpenAndCompact** (v10.8) - Interrupted compactions can resume
5. **Per-key point lock manager** (v10.7) - Better transaction contention handling

### Active Development Areas
- **Wide columns** (multi-field entities)
- **Tiered compaction** (hot/warm/cold data separation)
- **User-Defined Indexes (UDI)** (custom index structures)
- **Remote compaction** (off-host processing)
- **Async I/O improvements**

---

## Why Study This Codebase?

### Educational Value
✅ **LSM tree implementation** - Canonical example of write-optimized storage
✅ **Concurrency patterns** - Lock-free data structures, parallel algorithms
✅ **Design patterns** - Factory, Strategy, Iterator, Observer in production code
✅ **Systems programming** - Memory management, I/O optimization, threading
✅ **Performance engineering** - Profiling, benchmarking, tuning trade-offs
✅ **Large-scale C++** - 741K LOC project organization and modularity

### Production Relevance
- **Deployed at scale:** Meta, LinkedIn, Netflix, Pinterest, Airbnb, etc.
- **Multiple use cases:** Messaging, search indexing, time-series, caching
- **Battle-tested:** 13+ years of production use
- **Active development:** 100+ commits/month

---

## Quick Reference: Common Workflows

### Opening a Database
```cpp
#include "rocksdb/db.h"

rocksdb::DB* db;
rocksdb::Options options;
options.create_if_missing = true;
rocksdb::Status s = rocksdb::DB::Open(options, "/path/to/db", &db);
```

### Write Operations
```cpp
// Single put
db->Put(rocksdb::WriteOptions(), "key1", "value1");

// Atomic batch
rocksdb::WriteBatch batch;
batch.Put("key1", "value1");
batch.Put("key2", "value2");
batch.Delete("key3");
db->Write(rocksdb::WriteOptions(), &batch);
```

### Read Operations
```cpp
// Point read
std::string value;
db->Get(rocksdb::ReadOptions(), "key1", &value);

// Range scan
rocksdb::Iterator* it = db->NewIterator(rocksdb::ReadOptions());
for (it->SeekToFirst(); it->Valid(); it->Next()) {
    std::cout << it->key().ToString() << ": " << it->value().ToString();
}
delete it;
```

---

## Navigation Guide for This Analysis

### Initial Analysis (Start Here)
1. **00-quick-start.md** ← You are here
2. **repository-structure.md** - Detailed directory breakdown
3. **metrics-summary.md** - Quantitative code metrics
4. **terminology-glossary.md** - Project-specific vocabulary
5. **dependency-graph.md** - Third-party dependencies

### Blog Series (Deep Dives)
1. **01-architecture-overview.md** - LSM tree architecture
2. **02-deep-dive-lsm-implementation.md** - Write/read paths, compaction
3. **03-patterns-practices.md** - Design patterns & code organization
4. **04-extending-integrating.md** - APIs, plugins, customization
5. **05-performance-analysis.md** - Bottlenecks & optimization
6. **06-transaction-system.md** - ACID implementation
7. **07-future-directions.md** - Modern features & roadmap

### RFCs (Improvement Proposals)
- **00-prioritization-matrix.md** - Impact vs. effort analysis
- **RFC-0001** through **RFC-0010** - Specific proposals

### Diagrams
- **architecture-overview.mermaid** - System architecture
- **write-path-flow.mermaid** - Write operation flow
- **read-path-flow.mermaid** - Read operation flow
- **compaction-strategies.mermaid** - Compaction decision trees

---

## Key Observations

### Strengths
✅ **Excellent configurability** - 2000+ tunable options
✅ **Strong backward compatibility** - 13+ years of format stability
✅ **Comprehensive testing** - 229 test files, stress testing, fuzzing
✅ **Clear separation of concerns** - Modular architecture
✅ **Rich ecosystem** - Tools, bindings, community support
✅ **Active development** - Continuous improvements (v10.8 in Oct 2025)

### Challenges for New Contributors
⚠️ **Large codebase** - 741K LOC, steep learning curve
⚠️ **Concurrency complexity** - Subtle race conditions, lock hierarchies
⚠️ **Configuration explosion** - Too many options, tuning paralysis
⚠️ **LSM tree concepts** - Requires domain knowledge
⚠️ **Backward compatibility** - Hard to change core formats

---

## Next Steps

1. **For Architecture Understanding:** Read Blog 1 & 2
2. **For Contributing:** Study patterns in Blog 3, review CONTRIBUTING.md
3. **For Performance Tuning:** Read Blog 5, study options.h
4. **For Feature Addition:** Review RFCs, study extension points in Blog 4
5. **For Deep Dive:** Start with db/db_impl/db_impl.h and follow call chains

---

## Additional Resources

- **Official Wiki:** https://github.com/facebook/rocksdb/wiki
- **Documentation:** In-code comments (very comprehensive)
- **Community:** [RocksDB Developers Public](https://www.facebook.com/groups/rocksdb.dev/)
- **Benchmarks:** `/tools/db_bench_tool.cc` (comprehensive workload simulator)
- **Examples:** `/examples/` directory (15 working samples)

---

**Analysis Scope:** This analysis focuses on commit `f6c9c3bf` (main branch, Nov 2025). The codebase evolves rapidly—always cross-reference with the latest documentation for production use.
