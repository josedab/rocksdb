//  Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).

#include "db/db_impl/db_impl_wal_recovery_parallel.h"

#include <algorithm>
#include <future>
#include <thread>

#include "db/column_family.h"
#include "db/db_impl/db_impl.h"
#include "db/log_reader.h"
#include "db/memtable.h"
#include "db/write_batch_internal.h"
#include "file/filename.h"
#include "logging/logging.h"
#include "port/port.h"
#include "rocksdb/env.h"
#include "rocksdb/memtablerep.h"
#include "rocksdb/write_batch.h"
#include "util/thread_local.h"

namespace ROCKSDB_NAMESPACE {

ParallelWALRecovery::ParallelWALRecovery(
    DBImpl* db, const ImmutableDBOptions& db_options,
    const std::unordered_map<uint32_t, ColumnFamilyData*>& cf_map)
    : db_(db), db_options_(db_options), cf_map_(cf_map) {}

bool ParallelWALRecovery::CanUseParallelRecovery() const {
  // Check if parallel recovery is enabled
  if (!db_options_.parallel_wal_recovery) {
    return false;
  }

  // Check if we have multiple column families or significant work
  // (single CF can still benefit from parallel recovery in future)
  if (cf_map_.empty()) {
    return false;
  }

  // Check if all column families support concurrent inserts
  if (!AllCFsSupportConcurrentInsert()) {
    ROCKS_LOG_INFO(db_options_.info_log,
                   "Parallel WAL recovery disabled: not all MemTable "
                   "representations support concurrent inserts");
    return false;
  }

  return true;
}

bool ParallelWALRecovery::AllCFsSupportConcurrentInsert() const {
  for (const auto& cf_entry : cf_map_) {
    ColumnFamilyData* cfd = cf_entry.second;
    if (cfd == nullptr) {
      continue;
    }

    // Check if the MemTable factory supports concurrent inserts
    const auto* memtable_factory =
        cfd->ioptions()->memtable_factory.get();
    if (memtable_factory == nullptr ||
        !memtable_factory->IsInsertConcurrentlySupported()) {
      ROCKS_LOG_WARN(db_options_.info_log,
                     "Column family '%s' does not support concurrent inserts",
                     cfd->GetName().c_str());
      return false;
    }
  }
  return true;
}

int ParallelWALRecovery::GetNumRecoveryThreads(size_t num_partitions) const {
  int max_threads = db_options_.max_wal_recovery_threads;

  // If max_threads is 0, use number of CPU cores
  if (max_threads <= 0) {
    max_threads = std::thread::hardware_concurrency();
    if (max_threads <= 0) {
      max_threads = 4;  // Fallback default
    }
  }

  // Cap at 32 threads to avoid over-subscription
  max_threads = std::min(max_threads, 32);

  // Don't use more threads than partitions
  int num_threads = std::min(max_threads, static_cast<int>(num_partitions));

  // Use at least 1 thread
  return std::max(1, num_threads);
}

Status ParallelWALRecovery::Recover(
    const std::vector<uint64_t>& wal_numbers, SequenceNumber* next_sequence,
    std::unordered_map<int, VersionEdit>* version_edits) {

  if (!CanUseParallelRecovery()) {
    // Fall back to single-threaded recovery
    ROCKS_LOG_INFO(db_options_.info_log,
                   "Falling back to single-threaded WAL recovery");
    return Status::NotSupported("Parallel recovery not available");
  }

  ROCKS_LOG_INFO(db_options_.info_log,
                 "Starting parallel WAL recovery for %zu WAL files",
                 wal_numbers.size());

  uint64_t min_wal_number = 0;
  if (!db_->allow_2pc()) {
    // In non-2pc mode, we skip WALs that do not back unflushed data
    min_wal_number = db_->versions_->MinLogNumberWithUnflushedData();
  }

  // Phase 1: Analyze WAL files and extract tasks
  std::vector<RecoveryTask> tasks;
  Status s = AnalyzeWALFiles(wal_numbers, min_wal_number, &tasks);
  if (!s.ok()) {
    ROCKS_LOG_WARN(db_options_.info_log,
                   "Failed to analyze WAL files: %s. Falling back to "
                   "single-threaded recovery",
                   s.ToString().c_str());
    return s;
  }

  if (tasks.empty()) {
    ROCKS_LOG_INFO(db_options_.info_log, "No WAL recovery tasks to process");
    return Status::OK();
  }

  ROCKS_LOG_INFO(db_options_.info_log,
                 "Extracted %zu recovery tasks from WAL files", tasks.size());

  // Phase 2: Partition tasks by column family
  auto partitions = PartitionTasksByCF(tasks);

  ROCKS_LOG_INFO(db_options_.info_log,
                 "Partitioned tasks into %zu column families",
                 partitions.size());

  // Phase 3: Execute tasks in parallel
  s = ExecuteTasksInParallel(partitions, next_sequence, version_edits);
  if (!s.ok()) {
    ROCKS_LOG_ERROR(db_options_.info_log,
                    "Parallel WAL recovery failed: %s", s.ToString().c_str());
    return s;
  }

  ROCKS_LOG_INFO(db_options_.info_log,
                 "Parallel WAL recovery completed successfully. "
                 "Processed %lu tasks, %lu bytes",
                 total_tasks_processed_.load(),
                 total_bytes_processed_.load());

  return Status::OK();
}

Status ParallelWALRecovery::AnalyzeWALFiles(
    const std::vector<uint64_t>& wal_numbers, uint64_t min_wal_number,
    std::vector<RecoveryTask>* tasks) {

  // For now, we'll do sequential WAL analysis.
  // In the future, this could be parallelized as well.
  for (uint64_t wal_number : wal_numbers) {
    if (wal_number < min_wal_number) {
      ROCKS_LOG_INFO(db_options_.info_log,
                     "Skipping log #%" PRIu64
                     " since it is older than min log to keep #%" PRIu64,
                     wal_number, min_wal_number);
      continue;
    }

    std::string fname =
        LogFileName(db_options_.GetWalDir(), wal_number);

    std::unique_ptr<SequentialFileReader> file_reader;
    {
      std::unique_ptr<FSSequentialFile> file;
      Status s = db_options_.fs->NewSequentialFile(
          fname, db_options_.file_options, &file, nullptr);
      if (!s.ok()) {
        // File might not exist or be inaccessible
        ROCKS_LOG_WARN(db_options_.info_log,
                       "Cannot open WAL file %s: %s", fname.c_str(),
                       s.ToString().c_str());
        continue;
      }
      file_reader.reset(new SequentialFileReader(
          std::move(file), fname, db_options_.log_readahead_size,
          db_->io_tracer_, /*listeners=*/{}, /*rate_limiter=*/nullptr,
          /*verify_and_reconstruct_read=*/false));
    }

    // Create log reader
    log::Reader reader(db_options_.info_log, std::move(file_reader),
                       nullptr /*reporter*/, true /*checksum*/, wal_number,
                       db_options_.track_and_verify_wals, false /*stop_replay_for_corruption*/,
                       min_wal_number, log::Reader::PredecessorWALInfo());

    std::string scratch;
    Slice record;
    while (reader.ReadRecord(&record, &scratch,
                             db_options_.wal_recovery_mode)) {
      if (record.size() < WriteBatchInternal::kHeader) {
        continue;
      }

      WriteBatch batch;
      Status s = WriteBatchInternal::SetContents(&batch, record);
      if (!s.ok()) {
        ROCKS_LOG_WARN(db_options_.info_log,
                       "Failed to decode WriteBatch: %s",
                       s.ToString().c_str());
        continue;
      }

      SequenceNumber seq = WriteBatchInternal::Sequence(&batch);
      int count = WriteBatchInternal::Count(&batch);

      // Extract column family ID (we'll use the first CF in the batch)
      // In a more sophisticated implementation, we could split batches
      // that span multiple CFs
      uint32_t cf_id = 0;  // Default CF

      // For simplicity, we extract the CF from the batch content
      // A more robust approach would parse the batch structure
      if (batch.HasPut() || batch.HasDelete()) {
        // We'll determine CF when applying the task
        cf_id = 0;
      }

      tasks->emplace_back(wal_number, reader.LastRecordOffset(),
                         record.size(), seq, seq + count - 1, cf_id, record);
    }
  }

  return Status::OK();
}

std::map<uint32_t, std::vector<RecoveryTask>>
ParallelWALRecovery::PartitionTasksByCF(
    const std::vector<RecoveryTask>& tasks) {

  std::map<uint32_t, std::vector<RecoveryTask>> partitions;

  for (const auto& task : tasks) {
    // For now, we partition by column family ID
    // Note: A WriteBatch can contain writes to multiple CFs,
    // so in a more sophisticated implementation, we might need to
    // split batches or use finer-grained locking
    partitions[task.column_family_id].push_back(task);
  }

  // If we have tasks with CF ID 0 (default), we need to be more careful
  // For now, we'll process them separately
  return partitions;
}

Status ParallelWALRecovery::ExecuteTasksInParallel(
    const std::map<uint32_t, std::vector<RecoveryTask>>& partitions,
    SequenceNumber* next_sequence,
    std::unordered_map<int, VersionEdit>* version_edits) {

  int num_threads = GetNumRecoveryThreads(partitions.size());

  ROCKS_LOG_INFO(db_options_.info_log,
                 "Using %d threads for parallel WAL recovery", num_threads);

  std::atomic<SequenceNumber> max_sequence{*next_sequence};
  std::vector<std::future<Status>> futures;
  std::vector<Status> results;

  // Create worker threads
  for (const auto& partition : partitions) {
    uint32_t cf_id = partition.first;
    const auto& tasks = partition.second;

    // Launch worker
    auto future = std::async(
        std::launch::async,
        [this, cf_id, &tasks, &max_sequence]() {
          return ProcessCFPartition(cf_id, tasks, &max_sequence);
        });

    futures.push_back(std::move(future));

    // Limit number of concurrent threads
    if (futures.size() >= static_cast<size_t>(num_threads)) {
      // Wait for one to complete
      for (auto& f : futures) {
        results.push_back(f.get());
      }
      futures.clear();
    }
  }

  // Wait for remaining tasks
  for (auto& future : futures) {
    results.push_back(future.get());
  }

  // Check if any worker failed
  for (const auto& s : results) {
    if (!s.ok()) {
      return s;
    }
  }

  // Update next_sequence
  *next_sequence = max_sequence.load();

  return Status::OK();
}

Status ParallelWALRecovery::ProcessCFPartition(
    uint32_t cf_id, const std::vector<RecoveryTask>& tasks,
    std::atomic<SequenceNumber>* max_sequence) {

  // Find the column family
  auto cf_iter = cf_map_.find(cf_id);
  ColumnFamilyData* cfd = nullptr;

  if (cf_iter != cf_map_.end()) {
    cfd = cf_iter->second;
  } else {
    // Try to find default CF
    cf_iter = cf_map_.find(0);
    if (cf_iter != cf_map_.end()) {
      cfd = cf_iter->second;
    }
  }

  if (cfd == nullptr) {
    ROCKS_LOG_WARN(db_options_.info_log,
                   "Column family %u not found, skipping %zu tasks",
                   cf_id, tasks.size());
    return Status::OK();
  }

  ROCKS_LOG_INFO(db_options_.info_log,
                 "Processing %zu tasks for column family '%s'",
                 tasks.size(), cfd->GetName().c_str());

  SequenceNumber local_max_seq = 0;
  for (const auto& task : tasks) {
    Status s = ApplyRecoveryTask(task, cfd, &local_max_seq);
    if (!s.ok()) {
      ROCKS_LOG_ERROR(db_options_.info_log,
                      "Failed to apply recovery task: %s",
                      s.ToString().c_str());
      return s;
    }

    total_tasks_processed_.fetch_add(1);
    total_bytes_processed_.fetch_add(task.record_size);
  }

  // Update global max sequence
  SequenceNumber current_max = max_sequence->load();
  while (local_max_seq > current_max &&
         !max_sequence->compare_exchange_weak(current_max, local_max_seq)) {
    // Keep trying until we successfully update or find a larger value
  }

  return Status::OK();
}

Status ParallelWALRecovery::ApplyRecoveryTask(const RecoveryTask& task,
                                              ColumnFamilyData* cfd,
                                              SequenceNumber* max_seq) {
  // Decode the WriteBatch
  WriteBatch batch;
  Slice record(task.record_data);
  Status s = WriteBatchInternal::SetContents(&batch, record);
  if (!s.ok()) {
    return s;
  }

  // Get the active memtable for this CF
  MemTable* mem = cfd->mem();
  if (mem == nullptr) {
    return Status::Corruption("MemTable is null for CF " + cfd->GetName());
  }

  // Insert into memtable using concurrent insert
  // We need to use the batch handler to iterate through the batch
  s = WriteBatchInternal::InsertInto(
      &batch, cfd, nullptr /*flush_scheduler*/, nullptr /*trim_history_scheduler*/,
      true /*ignore_missing_column_families*/, 0 /*log_number*/, mem,
      nullptr /*memtable_list*/, nullptr /*seq_per_batch*/, false /*batch_per_txn*/);

  if (!s.ok()) {
    return s;
  }

  // Update max sequence
  SequenceNumber seq = WriteBatchInternal::Sequence(&batch);
  int count = WriteBatchInternal::Count(&batch);
  SequenceNumber end_seq = seq + count - 1;

  if (end_seq > *max_seq) {
    *max_seq = end_seq;
  }

  return Status::OK();
}

}  // namespace ROCKSDB_NAMESPACE
