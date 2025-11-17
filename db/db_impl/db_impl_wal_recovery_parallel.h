//  Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).
//
// Parallel WAL recovery implementation for RocksDB.
// This provides multi-threaded WAL replay during crash recovery to reduce
// database restart time.

#pragma once

#include <atomic>
#include <map>
#include <memory>
#include <vector>

#include "db/db_impl/db_impl.h"
#include "rocksdb/options.h"
#include "rocksdb/status.h"
#include "util/thread_local.h"

namespace ROCKSDB_NAMESPACE {

class WriteBatch;
class ColumnFamilyData;

// Represents a unit of work for parallel WAL recovery.
// Each task corresponds to a WriteBatch that needs to be replayed.
struct RecoveryTask {
  uint64_t log_number;           // WAL file number
  uint64_t file_offset;          // Offset in the WAL file
  size_t record_size;            // Size of the record
  SequenceNumber min_seq;        // Minimum sequence number in this batch
  SequenceNumber max_seq;        // Maximum sequence number in this batch
  uint32_t column_family_id;     // Column family ID
  std::string record_data;       // The actual WAL record data

  RecoveryTask() = default;
  RecoveryTask(uint64_t log_num, uint64_t offset, size_t size,
               SequenceNumber min_s, SequenceNumber max_s, uint32_t cf_id,
               const Slice& data)
      : log_number(log_num),
        file_offset(offset),
        record_size(size),
        min_seq(min_s),
        max_seq(max_s),
        column_family_id(cf_id),
        record_data(data.data(), data.size()) {}
};

// Handles parallel WAL recovery by partitioning tasks and executing them
// across multiple threads.
class ParallelWALRecovery {
 public:
  ParallelWALRecovery(DBImpl* db, const ImmutableDBOptions& db_options,
                      const std::unordered_map<uint32_t, ColumnFamilyData*>& cf_map);

  ~ParallelWALRecovery() = default;

  // Main entry point: performs parallel WAL recovery.
  // Returns OK on success, or an error status on failure.
  // If parallel recovery fails or is not supported, this function will
  // automatically fall back to single-threaded recovery.
  Status Recover(const std::vector<uint64_t>& wal_numbers,
                 SequenceNumber* next_sequence,
                 std::unordered_map<int, VersionEdit>* version_edits);

  // Check if parallel recovery can be used based on current configuration
  // and MemTable capabilities.
  bool CanUseParallelRecovery() const;

 private:
  // Phase 1: Analyze WAL files and extract recovery tasks
  Status AnalyzeWALFiles(const std::vector<uint64_t>& wal_numbers,
                         uint64_t min_wal_number,
                         std::vector<RecoveryTask>* tasks);

  // Phase 2: Partition tasks by column family
  std::map<uint32_t, std::vector<RecoveryTask>> PartitionTasksByCF(
      const std::vector<RecoveryTask>& tasks);

  // Phase 3: Execute tasks in parallel
  Status ExecuteTasksInParallel(
      const std::map<uint32_t, std::vector<RecoveryTask>>& partitions,
      SequenceNumber* next_sequence,
      std::unordered_map<int, VersionEdit>* version_edits);

  // Worker function that processes tasks for a single column family
  Status ProcessCFPartition(uint32_t cf_id,
                           const std::vector<RecoveryTask>& tasks,
                           std::atomic<SequenceNumber>* max_sequence);

  // Apply a single recovery task (insert WriteBatch into MemTable)
  Status ApplyRecoveryTask(const RecoveryTask& task,
                          ColumnFamilyData* cfd,
                          SequenceNumber* max_seq);

  // Determine the number of threads to use for recovery
  int GetNumRecoveryThreads(size_t num_partitions) const;

  // Check if all column families support concurrent inserts
  bool AllCFsSupportConcurrentInsert() const;

  DBImpl* db_;
  const ImmutableDBOptions& db_options_;
  const std::unordered_map<uint32_t, ColumnFamilyData*>& cf_map_;

  // Statistics
  std::atomic<uint64_t> total_tasks_processed_{0};
  std::atomic<uint64_t> total_bytes_processed_{0};
};

}  // namespace ROCKSDB_NAMESPACE
