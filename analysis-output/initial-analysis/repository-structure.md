# RocksDB Repository Structure

**Analysis Date:** 2025-11-17
**Commit SHA:** `f6c9c3bf1cf05096e8ff8c03ded60c1e199edbb7`

---

## Directory Tree Overview

```
rocksdb/
├── db/                          # Core database engine (207K LOC, 303 files) ⭐⭐⭐
├── table/                       # SST file formats (128 files) ⭐⭐⭐
├── cache/                       # Block caching layer (34 files) ⭐⭐
├── memtable/                    # In-memory data structures (15 files) ⭐⭐
├── utilities/                   # Optional features (22 subdirs) ⭐⭐
├── include/rocksdb/             # Public API (78 headers) ⭐⭐⭐
├── tools/                       # Admin & benchmark tools (14 subdirs) ⭐
├── examples/                    # Working code samples (15 files) ⭐
├── test_util/                   # Testing utilities (8 files)
├── util/                        # General utilities (122 files) ⭐⭐
├── monitoring/                  # Metrics & profiling (16 files) ⭐
├── env/                         # Environment abstraction (11 files) ⭐
├── file/                        # File I/O operations (17 files) ⭐
├── port/                        # Platform-specific code (3 platforms)
├── memory/                      # Allocators & memory mgmt (15 files)
├── logging/                     # Application logging (6 files)
├── trace_replay/                # Trace recording/playback (8 files)
├── java/                        # Java JNI bindings
├── plugin/                      # External plugin support
├── fuzz/                        # Fuzzing test corpus
├── unreleased_history/          # Changelog staging area
├── docs/                        # Documentation website source
├── .github/                     # GitHub CI/CD workflows
├── buckifier/                   # Buck build generator
├── third-party/                 # Vendored dependencies
├── CMakeLists.txt               # CMake build (62KB)
├── Makefile                     # Unix build (99KB)
├── BUCK                         # Meta Buck build (664KB)
├── README.md                    # Project overview
├── HISTORY.md                   # Changelog (372KB)
├── CONTRIBUTING.md              # Contribution guide
└── [licenses, configs, etc.]
```

**Legend:**
- ⭐⭐⭐ = Critical for understanding core architecture
- ⭐⭐ = Important for understanding major features
- ⭐ = Useful for specific use cases or development

---

## Core Components (Detailed)

### 1. `/db/` - Database Engine Core (⭐⭐⭐)

**Size:** 207K LOC, 303 files
**Purpose:** Main database implementation, write/read paths, compaction, versioning

```
db/
├── db_impl/                     # Main DB implementation (9 files)
│   ├── db_impl.h                (2600+ LOC) Main class declaration
│   ├── db_impl.cc               (4500+ LOC) Core implementation
│   ├── db_impl_write.cc         Write path logic
│   ├── db_impl_read.cc          Read path logic
│   ├── db_impl_compaction_flush.cc  Compaction/flush coordination
│   ├── db_impl_open.cc          DB open/recovery
│   ├── db_impl_readonly.{h,cc} Read-only DB variant
│   ├── db_impl_secondary.{h,cc} Secondary/follower replica
│   └── db_impl_debug.cc         Debug utilities
│
├── compaction/                  # Compaction orchestration (33 files)
│   ├── compaction_job.{h,cc}    (1800+ LOC) Main compaction executor
│   ├── compaction_picker.h      Strategy selection interface
│   ├── compaction_picker_level.{h,cc}   Level-based compaction
│   ├── compaction_picker_universal.{h,cc}  Universal compaction
│   ├── compaction_picker_fifo.{h,cc}    FIFO compaction
│   ├── compaction_iterator.{h,cc}  Merging iterator for compaction
│   ├── compaction_service.{h,cc}  Remote compaction support
│   ├── tiered_compaction_picker.{h,cc}  Temperature-based tiering
│   └── [25 more files]          Subcompactions, scoring, state
│
├── blob/                        # Large value separation (47 files)
│   ├── blob_file_reader.{h,cc}  Reading blob files
│   ├── blob_file_builder.{h,cc} Writing blob files
│   ├── blob_source.{h,cc}       Blob value retrieval with caching
│   ├── blob_file_cache.{h,cc}   File handle caching
│   ├── blob_garbage_meter.{h,cc} Garbage tracking
│   └── [40+ more files]         Blob compaction, iterators, tests
│
├── wide/                        # Wide-column entities (7 files, v7.4+)
│   ├── wide_column_serialization.{h,cc}  Encoding/decoding
│   └── wide_columns_helper.{h,cc}  Utility functions
│
├── version_set.{h,cc}           (1863+7920 LOC) ⭐⭐⭐ LSM state machine
├── version_edit.{h,cc}          (1050+1428 LOC) Version changes/manifest
├── version_builder.{h,cc}       Applies version edits
├── version_edit_handler.{h,cc}  Recovery from manifest
│
├── log_writer.{h,cc}            WAL writing
├── log_reader.{h,cc}            WAL reading/recovery
├── log_format.h                 WAL record format specification
│
├── memtable.{h,cc}              MemTable interface
├── memtable_list.{h,cc}         Active + immutable memtables
│
├── write_thread.{h,cc}          (200+ LOC) Parallel write coordination ⭐⭐
├── write_batch.cc               Atomic write batch implementation
├── write_batch_internal.h       Internal batch format
├── write_controller.{h,cc}      Write throttling/stalling
│
├── flush_job.{h,cc}             MemTable → SST flushing
├── flush_scheduler.{h,cc}       Flush scheduling policy
│
├── column_family.{h,cc}         Column family metadata
├── db_iter.{h,cc}               User-facing iterator
├── dbformat.{h,cc}              Internal key format (user_key + seqno + type)
│
├── builder.{h,cc}               Table building utilities
├── table_cache.{h,cc}           SST file handle caching
│
├── merge_helper.{h,cc}          Merge operator application
├── merge_context.h              Merge operand accumulation
│
├── snapshot_impl.{h,cc}         Snapshot implementation
├── range_del_aggregator.{h,cc}  Range deletion tracking
├── range_tombstone_fragmenter.{h,cc}  Range tombstone management
│
├── error_handler.{h,cc}         I/O error recovery
├── event_helpers.{h,cc}         EventListener notification
│
└── [100+ more files]            Iterators, repair, statistics, utilities
```

**Key Files to Read First:**
1. `db_impl/db_impl.h` - Main API implementation
2. `version_set.h` - Understand LSM state management
3. `write_thread.h` - Write path concurrency
4. `compaction/compaction_job.h` - Background processing

---

### 2. `/table/` - SST File Formats (⭐⭐⭐)

**Size:** ~65K LOC, 128 files
**Purpose:** On-disk sorted table implementations

```
table/
├── block_based/                 # Primary SST format (15 files) ⭐⭐⭐
│   ├── block_based_table_factory.{h,cc}  Factory implementation
│   ├── block_based_table_builder.{h,cc}  (1400+ LOC) SST writing
│   ├── block_based_table_reader.{h,cc}   (1600+ LOC) SST reading
│   ├── block.{h,cc}             Single data block representation
│   ├── block_builder.{h,cc}     Block construction
│   ├── block_prefetcher.{h,cc}  Prefetching logic
│   ├── index_builder.{h,cc}     Multi-level index building
│   ├── partitioned_index_reader.{h,cc}  Large file indexing
│   ├── partitioned_index_iterator.{h,cc}  Index traversal
│   ├── filter_block.{h,cc}      Bloom filter integration
│   ├── data_block_hash_index.{h,cc}  In-block hashing
│   ├── cachable_entry.h         Cache integration
│   └── [3 more files]           Utilities
│
├── plain/                       # Plain table format (4 files)
│   ├── plain_table_factory.{h,cc}   Prefix-based, memory-optimized
│   ├── plain_table_builder.{h,cc}   Writing
│   ├── plain_table_reader.{h,cc}    Reading
│   └── plain_table_key_coding.{h,cc}  Encoding
│
├── cuckoo/                      # Cuckoo hash table (3 files)
│   ├── cuckoo_table_factory.{h,cc}   Hash-based (static workloads)
│   ├── cuckoo_table_builder.{h,cc}   Building
│   └── cuckoo_table_reader.{h,cc}    Reading
│
├── adaptive/                    # Adaptive table selection (2 files)
│   ├── adaptive_table_factory.{h,cc}  Runtime format switching
│
├── table_factory.cc             Base factory implementation
├── table_reader.h               Abstract reader interface
├── table_builder.h              Abstract builder interface
├── table_properties.{h,cc}      Metadata (file size, key count, etc.)
├── table_properties_collector.h  Custom metadata collectors
│
├── format.{h,cc}                SST file format specification
├── block_fetcher.{h,cc}         Block I/O with decompression
├── get_context.{h,cc}           Point lookup context
├── multiget_context.h           Batch lookup context
│
├── iterator_wrapper.h           Iterator utilities
├── internal_iterator.h          Internal iterator interface
├── two_level_iterator.{h,cc}    Index + data block iteration
├── merging_iterator.{h,cc}      Multi-source merge
│
├── sst_file_reader.{h,cc}       Standalone SST file reading
├── sst_file_writer.{h,cc}       Bulk SST generation
│
└── [30+ more files]             Utilities, tests
```

**SST Format Comparison:**

| Format | Use Case | Strengths | Weaknesses |
|--------|----------|-----------|------------|
| **BlockBased** (default) | General purpose | Compression, caching, flexibility | Moderate memory |
| **Plain** | Memory-mapped, prefix scans | Low memory, fast prefix | No compression |
| **Cuckoo** | Static datasets | O(1) lookup | No range scans |
| **Adaptive** | Mixed workloads | Runtime switching | Complexity |

---

### 3. `/cache/` - Block Caching (⭐⭐)

**Size:** ~25K LOC, 34 files
**Purpose:** In-memory block caching with LRU/Clock eviction

```
cache/
├── clock_cache.{h,cc}           HyperClockCache (default since v10.7) ⭐⭐
├── lru_cache.{h,cc}             Traditional LRU cache ⭐
├── cache.cc                     Base cache interface
├── sharded_cache.{h,cc}         Lock-free sharding for scalability
│
├── secondary_cache_adapter.{h,cc}  L2 cache integration
├── compressed_secondary_cache.{h,cc}  Compressed L2 cache
├── tiered_secondary_cache.{h,cc}  Multi-tier caching
│
├── cache_key.{h,cc}             Cache key generation
├── cache_reservation_manager.{h,cc}  Memory reservation
├── cache_entry_roles.h          Entry type classification
│
└── [24+ test/utility files]
```

**Cache Evolution:**
- **Pre-v10.7:** LRUCache (default)
- **v10.7+:** HyperClockCache (better scalability, lower contention)

---

### 4. `/memtable/` - In-Memory Structures (⭐⭐)

**Size:** ~15K LOC, 15 files
**Purpose:** Configurable in-memory write buffers

```
memtable/
├── skiplist.h                   Lock-free skiplist (default) ⭐⭐
├── memtablerep.h                MemTable representation interface
├── inlineskiplist.h             Optimized skiplist variant
│
├── hash_skiplist_rep.cc         Hash + skiplist hybrid
├── hash_linklist_rep.cc         Hash + linked list
├── vector_rep.cc                Sorted vector (bulk load)
├── write_buffer_manager.cc      Memory budget management
│
└── [8+ test files]
```

**MemTable Variants:**

| Type | Concurrency | Read Perf | Write Perf | Memory |
|------|------------|-----------|------------|--------|
| **SkipList** | High | O(log N) | O(log N) | Moderate |
| **HashSkipList** | Medium | O(1) prefix | O(log N) | Higher |
| **Vector** | None | O(log N) | Append-only | Lower |

---

### 5. `/utilities/` - Optional Features (⭐⭐)

**Size:** ~85K LOC, 22 subdirectories
**Purpose:** Extended functionality (transactions, backups, TTL, etc.)

```
utilities/
├── transactions/                ACID transactions (20+ files) ⭐⭐
│   ├── pessimistic_transaction.{h,cc}  Locking-based transactions
│   ├── optimistic_transaction.{h,cc}   Lock-free validation
│   ├── transaction_db_impl.{h,cc}  Transaction-enabled DB
│   ├── write_prepared_txn.{h,cc}  Write-prepared isolation
│   ├── write_unprepared_txn.{h,cc}  Write-unprepared (long txns)
│   └── [15+ files]              Lock managers, utilities
│
├── backup/                      Backup/restore (10 files) ⭐
│   ├── backup_engine.cc         Backup creation/restoration
│   └── backup_engine_impl.{h,cc}  Implementation
│
├── checkpoint/                  Checkpointing (2 files) ⭐
│   └── checkpoint_impl.{h,cc}   Consistent snapshots
│
├── blob_db/                     Large value optimization (10 files)
│   └── blob_db_impl.{h,cc}      BlobDB wrapper
│
├── ttl/                         Time-to-live (2 files)
│   └── db_ttl_impl.{h,cc}       TTL-based expiration
│
├── write_batch_with_index/     Indexed write batches (5 files)
│   └── write_batch_with_index.cc  Read-your-writes within batch
│
├── merge_operators/             Built-in merge operators (8 files)
│   ├── string_append/           String concatenation
│   ├── uint64add.cc             Counter increment
│   ├── max.cc                   Max value
│   └── [5 more]                 Specialized merges
│
├── options/                     Options utilities (5 files)
│   └── options_util.{h,cc}      Options serialization
│
├── memory/                      Memory introspection (2 files)
│   └── memory_util.{h,cc}       Memory usage tracking
│
├── trace/                       Trace recording (5 files)
│   └── replayer_impl.{h,cc}     Trace replay
│
├── table_properties_collectors/  Custom metadata (3 files)
├── compaction_filters/          Built-in filters (3 files)
├── cassandra/                   Cassandra-specific ops (5 files)
├── persistent_cache/            Persistent cache (5 files)
├── simulator_cache/             Cache simulation (3 files)
├── secondary_index/             Secondary indexing (experimental)
├── agg_merge/                   Aggregation merge ops
├── option_change_migration/     Options migration
├── leveldb_options/             LevelDB compatibility
└── convenience/                 Helper functions
```

---

### 6. `/include/rocksdb/` - Public API (⭐⭐⭐)

**Size:** ~120K LOC, 78 header files
**Purpose:** Public interface (everything users interact with)

```
include/rocksdb/
├── db.h                         (114KB) Main DB interface ⭐⭐⭐
├── options.h                    (136KB) All configuration options ⭐⭐⭐
├── status.h                     Error handling ⭐⭐
├── slice.h                      Lightweight string reference
├── iterator.h                   Iteration interface ⭐⭐
├── write_batch.h                Atomic write batches
│
├── table.h                      (47KB) SST format interfaces ⭐
├── cache.h                      (28KB) Cache interfaces ⭐
├── filter_policy.h              Bloom filter configuration
├── comparator.h                 Custom key ordering
├── merge_operator.h             Custom merge logic ⭐
├── compaction_filter.h          Custom compaction filtering
│
├── listener.h                   (35KB) Event callbacks ⭐
├── statistics.h                 (31KB) Metrics collection ⭐
├── perf_context.h               (14KB) Per-op profiling
├── iostats_context.h            I/O statistics
│
├── transaction.h                Transaction interface
├── transaction_log.h            WAL access
├── snapshot.h                   Snapshot interface
│
├── env.h                        Environment abstraction
├── file_system.h                File I/O abstraction
├── rate_limiter.h               I/O rate limiting
│
├── sst_file_writer.h            Bulk SST generation
├── sst_file_reader.h            Standalone SST reading
│
├── utilities/                   Utility headers (20+ files)
│   ├── transaction_db.h         TransactionDB interface
│   ├── optimistic_transaction_db.h
│   ├── backup_engine.h          Backup interface
│   ├── checkpoint.h             Checkpoint interface
│   ├── stackable_db.h           DB wrapper base class
│   └── [15+ more]               TTL, sim cache, etc.
│
├── c.h                          (168KB) C API (comprehensive)
├── advanced_options.h           Advanced tuning
├── advanced_cache.h             Cache details
├── table_properties.h           SST metadata
├── types.h                      Type definitions
├── version.h                    Version macros
├── rocksdb_namespace.h          Namespace configuration
│
└── [40+ more headers]           Specialized interfaces
```

**Most Important Headers (Start Here):**
1. `db.h` - Core API (Open, Get, Put, Delete, NewIterator)
2. `options.h` - Configuration (100+ options, excellent docs)
3. `status.h` - Error handling pattern
4. `iterator.h` - Range scan interface
5. `write_batch.h` - Atomic writes

---

### 7. `/tools/` - Administrative Tools (⭐)

**Size:** ~40K LOC, 14 subdirectories
**Purpose:** Database inspection, benchmarking, administration

```
tools/
├── db_bench_tool.cc             (15K LOC) Comprehensive benchmark suite ⭐⭐
├── ldb_tool.cc                  (2K LOC) CLI database inspector ⭐
├── sst_dump_tool.cc             (1.5K LOC) SST file analyzer ⭐
├── db_stress_tool/              (400K LOC) Stress testing framework ⭐
│   └── [comprehensive random testing]
│
├── block_cache_analyzer/        Cache behavior analysis (5 files)
├── dump/                        Data dumping utilities
├── advisor/                     Performance advisor (Python)
│   └── db_options_parser.py     Options recommendation
│
├── check_format_compatible.sh   Format compatibility testing
├── write_stress_runner.py       Write stress orchestration
├── reduce_levels.cc             Level count reduction
├── db_repl_stress.cc            Replication stress test
├── blob_dump.cc                 Blob file inspection
│
└── [10+ more utilities]         Migration, repair, benchmarks
```

**Essential Tools:**
- **db_bench**: Industry-standard benchmark (fillseq, fillrandom, readrandom, etc.)
- **ldb**: Command-line DB shell (get, put, scan, compact, etc.)
- **sst_dump**: Inspect SST file contents and metadata
- **db_stress**: Random operation stress testing with crash injection

---

### 8. `/examples/` - Code Samples (⭐)

**Size:** ~3K LOC, 15 files
**Purpose:** Working code demonstrating common patterns

```
examples/
├── simple_example.cc            Basic open/put/get operations ⭐
├── column_families_example.cc  Column family usage ⭐
├── compact_files_example.cc    Manual compaction
├── transaction_example.cc      ACID transactions ⭐
├── optimistic_transaction_example.cc  Optimistic concurrency
├── options_file_example.cc     Options persistence
├── rocksdb_backup_restore_example.cc  Backup/restore
├── multi_processes_example.cc  Concurrent processes
├── c_simple_example.c          C API usage
├── speedb_customizable_example.cc  Plugin system
└── [5 more examples]           Various features
```

---

### 9. `/util/` - Utilities (⭐⭐)

**Size:** ~80K LOC, 122 files
**Purpose:** General-purpose utilities used throughout

```
util/
├── coding.{h,cc}                Varint encoding/decoding ⭐
├── hash.{h,cc}                  Hash functions (murmurhash, xxhash)
├── crc32c.{h,cc}                CRC32C checksums
├── bloom.{h,cc}                 Bloom filter implementation
│
├── threadpool_imp.{h,cc}        Thread pool ⭐
├── concurrent_task_limiter_impl.{h,cc}  Task parallelism control
├── timer_queue.{h,cc}           Scheduled tasks
│
├── status.cc                    Status implementation
├── slice.cc                     Slice utilities
├── comparator.cc                Built-in comparators
│
├── dynamic_bloom.{h,cc}         Dynamic bloom filters
├── ribbon_config.h              Ribbon filter (modern alternative)
├── math.h                       Math utilities (log2, etc.)
│
├── random.h                     Pseudo-random generation
├── mutexlock.h                  RAII lock guards
├── autovector.h                 Stack-allocated vector
├── hash_map.h                   Custom hash map
│
├── compression.h                Compression utilities
├── string_util.{h,cc}           String manipulation
├── file_util.{h,cc}             File utilities
├── filename.{h,cc}              Filename generation
│
└── [90+ more files]             Diverse utilities
```

---

### 10. `/monitoring/` - Observability (⭐)

**Size:** ~12K LOC, 16 files
**Purpose:** Metrics, profiling, instrumentation

```
monitoring/
├── statistics.{h,cc}            Metrics collection implementation
├── perf_context.{h,cc}          Per-operation profiling
├── perf_level.{h,cc}            Profiling granularity control
├── iostats_context.{h,cc}       I/O statistics
│
├── instrumented_mutex.{h,cc}    Mutex with wait time tracking
├── histogram.{h,cc}             Latency histograms
├── histogram_windowing.{h,cc}   Time-windowed histograms
│
├── thread_status_util.{h,cc}    Thread activity tracking
├── thread_status_updater.{h,cc} Thread status publishing
│
└── [7+ more files]              Utilities, event logging
```

---

### 11. `/env/` & `/file/` - I/O Abstraction (⭐)

**Purpose:** Platform-independent I/O with pluggable implementations

```
env/
├── env.cc                       Environment abstraction base
├── env_posix.cc                 POSIX implementation
├── env_chroot.cc                Chroot environment
├── io_posix.{h,cc}              POSIX I/O operations
├── file_system.cc               FileSystem abstraction
├── fs_posix.cc                  POSIX FileSystem
├── composite_env_wrapper.h      Environment composition
└── [4 more files]               Mock, test utilities

file/
├── random_access_file_reader.{h,cc}  Buffered random access
├── sequence_file_reader.{h,cc}       Sequential reads
├── writable_file_writer.{h,cc}       Buffered writes
├── read_write_util.{h,cc}            I/O utilities
├── filename.{h,cc}                   Filename conventions
├── file_prefetch_buffer.{h,cc}       Prefetching
├── file_util.{h,cc}                  File operations
├── line_file_reader.{h,cc}           Line-by-line reading
└── [9+ more files]                   Utilities, tests
```

---

### 12. `/memory/` - Memory Management (⭐)

```
memory/
├── arena.{h,cc}                 Thread-safe memory pools ⭐
├── concurrent_arena.{h,cc}      Concurrent allocation
├── allocator.h                  Allocator interface
├── jemalloc_nodump_allocator.{h,cc}  Jemalloc integration
├── memkind_kmem_allocator.{h,cc}     Intel Optane support
├── memory_allocator.h           Custom allocator interface
└── [9+ more files]              Utilities, tests
```

---

### 13. Supporting Directories

```
logging/                         Application-level logging
├── logging.h                    Log macros (ROCKS_LOG_INFO, etc.)
├── log_buffer.{h,cc}            Buffered logging
└── [4 more files]

port/                            Platform-specific code
├── port_posix.h                 POSIX definitions
├── port_win.h                   Windows definitions
└── port_dirent.h                Directory iteration

trace_replay/                    Trace recording/playback
├── trace_replay.{h,cc}          Trace interface
├── trace_record.{h,cc}          Record format
├── trace_record_handler.{h,cc}  Record processing
└── [5 more files]

test_util/                       Testing utilities
├── testharness.{h,cc}           Test framework
├── testutil.{h,cc}              Test helpers
├── sync_point.{h,cc}            Synchronization injection
└── [5 more files]

java/                            Java JNI bindings
├── rocksjni/                    JNI implementation
├── src/                         Java classes
└── crossbuild/                  Cross-platform builds

fuzz/                            Fuzzing corpus
├── db_fuzzer.cc                 Main fuzzer
└── proto/                       Protobuf specs

plugin/                          External plugin support
└── speedb/                      Example plugin

docs/                            Documentation website (Jekyll)
└── _posts/                      Blog posts
```

---

## Build System Files

### Primary Build Configurations

| File | Size | Purpose | Primary Platform |
|------|------|---------|-----------------|
| **CMakeLists.txt** | 62KB | Modern CMake build | All platforms (primary) |
| **Makefile** | 99KB | Traditional Make | Unix/Linux |
| **BUCK** | 664KB | Meta's Buck build | Meta internal |
| **thirdparty.inc** | 8KB | Third-party deps | Windows CMake |
| **Directory.Build.props** | 4KB | MSBuild config | Windows |

### Configuration Files

```
.clang-format                    Clang code formatting
.gitignore                       Git ignore patterns
.travis.yml                      Travis CI (deprecated)
.circleci/                       CircleCI configuration
.github/                         GitHub Actions CI/CD
CONTRIBUTING.md                  Contribution guidelines
CODE_OF_CONDUCT.md               Community standards
AUTHORS                          Contributors list
HISTORY.md                       (372KB) Detailed changelog
README.md                        Project overview
```

---

## Special Directories

### `/unreleased_history/` - Changelog Staging

```
unreleased_history/
├── README.txt                   Instructions for contributors
├── new_features/                Feature additions
├── public_api_changes/          API changes
├── behavior_changes/            Behavior modifications
├── bug_fixes/                   Bug fixes
└── performance_improvements/    Performance enhancements
```

Contributors add entries here; maintainers merge into HISTORY.md on release.

### `/buckifier/` - Buck Build Generator

Python scripts that generate BUCK files from other build configs.

---

## File Naming Conventions

### Pattern Recognition

| Pattern | Meaning | Example |
|---------|---------|---------|
| `*_test.cc` | Unit/integration test | `db_basic_test.cc` |
| `*_bench.cc` | Benchmark | `cache_bench.cc` |
| `*_impl.{h,cc}` | Implementation class | `db_impl.{h,cc}` |
| `*_internal.h` | Internal (non-public) | `write_batch_internal.h` |
| `*.proto` | Protocol buffers | `trace_record.proto` (if any) |
| `mock_*.{h,cc}` | Mock for testing | `mock_env.{h,cc}` |

---

## Navigation Tips

### Starting Points by Interest

**Want to understand LSM tree basics?**
→ Start: `include/rocksdb/db.h`, `db/db_impl/db_impl.h`, `db/version_set.h`

**Want to understand write path?**
→ Start: `db/write_thread.h`, `db/log_writer.h`, `memtable/skiplist.h`

**Want to understand read path?**
→ Start: `db/db_iter.h`, `table/block_based/block_based_table_reader.h`

**Want to understand compaction?**
→ Start: `db/compaction/compaction_job.h`, `db/compaction/compaction_picker.h`

**Want to add a feature?**
→ Start: Examples in `/examples/`, study factory patterns in `/include/rocksdb/`

**Want to contribute?**
→ Start: `CONTRIBUTING.md`, browse tests in `/db/*_test.cc`

---

## Critical Path Analysis

### Minimal Files for Basic Understanding (~20 files)

```
1. include/rocksdb/db.h           - Public API
2. include/rocksdb/options.h      - Configuration
3. include/rocksdb/status.h       - Error handling
4. db/db_impl/db_impl.h           - Implementation
5. db/version_set.h               - LSM state
6. db/write_thread.h              - Write coordination
7. db/log_writer.h                - WAL writing
8. db/memtable.h                  - MemTable interface
9. memtable/skiplist.h            - SkipList implementation
10. db/compaction/compaction_job.h - Compaction
11. table/block_based/block_based_table_reader.h - SST reading
12. table/block_based/block_based_table_builder.h - SST writing
13. cache/clock_cache.h           - Caching
14. util/coding.h                 - Encoding/decoding
15. db/dbformat.h                 - Internal key format
16. db/db_iter.h                  - User iterator
17. include/rocksdb/iterator.h    - Iterator interface
18. db/flush_job.h                - Flushing
19. env/env.h                     - I/O abstraction
20. memory/arena.h                - Memory allocation
```

---

## Summary Statistics

```
Total Directories:    ~50 major directories
Total Files:          1,325 C++ files (.cc + .h)
Core Engine (db/):    303 files, 207K LOC (28%)
Public API (include/): 78 files, 120K LOC (16%)
SST Formats (table/):  128 files, 65K LOC (9%)
Utilities:            ~400 files, 165K LOC (22%)
Tests:                229 files, ~230K LOC (31%)
Tools & Examples:     ~80 files, 43K LOC (6%)
Infrastructure:       ~255 files, 111K LOC (15%)
```

---

**Next:** See `terminology-glossary.md` for project-specific vocabulary, and dive into the blog series for deep technical analysis.
