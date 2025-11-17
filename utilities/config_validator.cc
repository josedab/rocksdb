// Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).

#include "rocksdb/config_validator.h"

#include <cmath>
#include <map>
#include <sstream>
#include <thread>

#include "cache/cache_entry_roles.h"
#include "rocksdb/advanced_cache.h"
#include "rocksdb/advanced_options.h"
#include "rocksdb/compression_type.h"
#include "rocksdb/env.h"
#include "rocksdb/options.h"
#include "rocksdb/table.h"
#include "util/compression.h"
#include "util/string_util.h"

namespace ROCKSDB_NAMESPACE {

namespace {

// Constants for validation
constexpr size_t kMB = 1024 * 1024;
constexpr size_t kGB = 1024 * kMB;
constexpr size_t kMinBlockCacheSize = 128 * kMB;
constexpr size_t kMinWriteBufferSize = 1 * kMB;
constexpr double kSystemMemoryUsageThreshold = 0.8;  // 80% of system memory
constexpr int kMaxBackgroundJobsMultiplier = 2;     // 2x CPU cores

// Global registry for custom validators
static std::map<std::string, std::function<Status(const Options&)>>*
    custom_validators = nullptr;

std::map<std::string, std::function<Status(const Options&)>>*
GetCustomValidators() {
  if (custom_validators == nullptr) {
    custom_validators =
        new std::map<std::string, std::function<Status(const Options&)>>();
  }
  return custom_validators;
}

// Helper to format bytes into human-readable string
std::string FormatBytes(size_t bytes) {
  if (bytes >= kGB) {
    return std::to_string(bytes / kGB) + "GB";
  } else if (bytes >= kMB) {
    return std::to_string(bytes / kMB) + "MB";
  } else if (bytes >= 1024) {
    return std::to_string(bytes / 1024) + "KB";
  }
  return std::to_string(bytes) + "B";
}

// Get available system memory
size_t GetSystemMemory() {
  // This is a simplified implementation
  // In production, this would query the actual system memory
#ifdef __linux__
  long pages = sysconf(_SC_PHYS_PAGES);
  long page_size = sysconf(_SC_PAGE_SIZE);
  if (pages > 0 && page_size > 0) {
    return static_cast<size_t>(pages) * static_cast<size_t>(page_size);
  }
#endif
  // Default to 8GB if we can't determine
  return 8ULL * kGB;
}

// Get available disk space for a path
Status GetAvailableDiskSpace(const std::string& dbpath, size_t* space) {
  if (dbpath.empty()) {
    return Status::InvalidArgument("dbpath is empty");
  }

  // Use default Env to get disk space
  Env* env = Env::Default();
  uint64_t free_space = 0;

  // Try to get free space for the path
  Status s = env->GetFreeSpace(dbpath, &free_space);
  if (s.ok()) {
    *space = static_cast<size_t>(free_space);
  } else {
    // If path doesn't exist, try parent directory
    std::string parent_path = dbpath;
    size_t last_slash = parent_path.find_last_of('/');
    if (last_slash != std::string::npos) {
      parent_path = parent_path.substr(0, last_slash);
      if (parent_path.empty()) {
        parent_path = "/";
      }
      s = env->GetFreeSpace(parent_path, &free_space);
      if (s.ok()) {
        *space = static_cast<size_t>(free_space);
      }
    }
  }

  return s;
}

// Check if a compression type is supported
bool IsCompressionSupported(CompressionType type) {
  switch (type) {
    case kNoCompression:
      return true;
    case kSnappyCompression:
      return Snappy_Supported();
    case kZlibCompression:
      return Zlib_Supported();
    case kBZip2Compression:
      return BZip2_Supported();
    case kLZ4Compression:
    case kLZ4HCCompression:
      return LZ4_Supported();
    case kXpressCompression:
      return XPRESS_Supported();
    case kZSTD:
      return ZSTD_Supported();
    default:
      return false;
  }
}

// Get compression type name
std::string GetCompressionName(CompressionType type) {
  switch (type) {
    case kNoCompression:
      return "None";
    case kSnappyCompression:
      return "Snappy";
    case kZlibCompression:
      return "Zlib";
    case kBZip2Compression:
      return "BZip2";
    case kLZ4Compression:
      return "LZ4";
    case kLZ4HCCompression:
      return "LZ4HC";
    case kXpressCompression:
      return "Xpress";
    case kZSTD:
      return "ZSTD";
    default:
      return "Unknown";
  }
}

// Get suggested compression type if current is not supported
std::string GetSuggestedCompression() {
  if (LZ4_Supported()) {
    return "kLZ4Compression";
  } else if (Snappy_Supported()) {
    return "kSnappyCompression";
  } else if (Zlib_Supported()) {
    return "kZlibCompression";
  }
  return "kNoCompression";
}

// Level 1: Syntax Validation - Type and range checks
Status ValidateSyntax(const Options& options, ValidationResult* result) {
  std::ostringstream error_msg;

  // Check write_buffer_size
  if (options.write_buffer_size == 0) {
    error_msg << "write_buffer_size must be > 0 (got 0). "
              << "Did you mean to use default (64MB)?";
    return Status::InvalidArgument(error_msg.str());
  }

  if (options.write_buffer_size < kMinWriteBufferSize) {
    error_msg << "write_buffer_size (" << FormatBytes(options.write_buffer_size)
              << ") is too small. Minimum recommended: "
              << FormatBytes(kMinWriteBufferSize) << ". "
              << "Very small write buffers can cause excessive flushing.";
    return Status::InvalidArgument(error_msg.str());
  }

  // Check max_write_buffer_number
  if (options.max_write_buffer_number == 0) {
    error_msg << "max_write_buffer_number must be > 0 (got 0).";
    return Status::InvalidArgument(error_msg.str());
  }

  if (options.max_write_buffer_number > 100) {
    result->warnings.push_back(
        "max_write_buffer_number (" +
        std::to_string(options.max_write_buffer_number) +
        ") is very high (>100). This may use excessive memory.");
  }

  // Check level0 triggers
  if (options.level0_stop_writes_trigger != 0 &&
      options.level0_file_num_compaction_trigger != 0 &&
      options.level0_stop_writes_trigger <=
          options.level0_file_num_compaction_trigger) {
    error_msg << "level0_stop_writes_trigger ("
              << options.level0_stop_writes_trigger
              << ") must be > level0_file_num_compaction_trigger ("
              << options.level0_file_num_compaction_trigger << "). "
              << "Otherwise writes stall before compaction starts.";
    return Status::InvalidArgument(error_msg.str());
  }

  if (options.level0_slowdown_writes_trigger != 0 &&
      options.level0_file_num_compaction_trigger != 0 &&
      options.level0_slowdown_writes_trigger <=
          options.level0_file_num_compaction_trigger) {
    error_msg << "level0_slowdown_writes_trigger ("
              << options.level0_slowdown_writes_trigger
              << ") must be > level0_file_num_compaction_trigger ("
              << options.level0_file_num_compaction_trigger << ").";
    return Status::InvalidArgument(error_msg.str());
  }

  if (options.level0_stop_writes_trigger != 0 &&
      options.level0_slowdown_writes_trigger != 0 &&
      options.level0_stop_writes_trigger <=
          options.level0_slowdown_writes_trigger) {
    error_msg << "level0_stop_writes_trigger ("
              << options.level0_stop_writes_trigger
              << ") must be > level0_slowdown_writes_trigger ("
              << options.level0_slowdown_writes_trigger << ").";
    return Status::InvalidArgument(error_msg.str());
  }

  // Check target_file_size_base for level compaction
  if (options.compaction_style == kCompactionStyleLevel &&
      options.target_file_size_base == 0) {
    error_msg << "target_file_size_base must be > 0 for level compaction "
              << "(got 0).";
    return Status::InvalidArgument(error_msg.str());
  }

  // Check max_bytes_for_level_base for level compaction
  if (options.compaction_style == kCompactionStyleLevel &&
      options.max_bytes_for_level_base == 0) {
    error_msg << "max_bytes_for_level_base must be > 0 for level compaction "
              << "(got 0).";
    return Status::InvalidArgument(error_msg.str());
  }

  // Check max_bytes_for_level_multiplier
  if (options.compaction_style == kCompactionStyleLevel &&
      options.max_bytes_for_level_multiplier <= 1) {
    error_msg << "max_bytes_for_level_multiplier ("
              << options.max_bytes_for_level_multiplier
              << ") must be > 1 for level compaction.";
    return Status::InvalidArgument(error_msg.str());
  }

  // Check max_background_jobs
  if (options.max_background_jobs < -1) {
    error_msg << "max_background_jobs (" << options.max_background_jobs
              << ") must be >= -1.";
    return Status::InvalidArgument(error_msg.str());
  }

  // Check max_open_files
  if (options.max_open_files != -1 && options.max_open_files < 1) {
    error_msg << "max_open_files must be -1 (unlimited) or > 0 (got "
              << options.max_open_files << ").";
    return Status::InvalidArgument(error_msg.str());
  }

  // Check soft_pending_compaction_bytes_limit and
  // hard_pending_compaction_bytes_limit
  if (options.soft_pending_compaction_bytes_limit > 0 &&
      options.hard_pending_compaction_bytes_limit > 0 &&
      options.soft_pending_compaction_bytes_limit >=
          options.hard_pending_compaction_bytes_limit) {
    error_msg << "soft_pending_compaction_bytes_limit ("
              << FormatBytes(options.soft_pending_compaction_bytes_limit)
              << ") must be < hard_pending_compaction_bytes_limit ("
              << FormatBytes(options.hard_pending_compaction_bytes_limit)
              << ").";
    return Status::InvalidArgument(error_msg.str());
  }

  // Check min_write_buffer_number_to_merge
  if (options.min_write_buffer_number_to_merge >
      options.max_write_buffer_number) {
    error_msg << "min_write_buffer_number_to_merge ("
              << options.min_write_buffer_number_to_merge
              << ") must be <= max_write_buffer_number ("
              << options.max_write_buffer_number << ").";
    return Status::InvalidArgument(error_msg.str());
  }

  if (options.min_write_buffer_number_to_merge == 0) {
    error_msg << "min_write_buffer_number_to_merge must be > 0 (got 0).";
    return Status::InvalidArgument(error_msg.str());
  }

  // Check bloom_locality
  if (options.bloom_locality > 1) {
    result->warnings.push_back(
        "bloom_locality > 1 is unusual and may not provide benefits.");
  }

  // Check arena_block_size
  if (options.arena_block_size != 0 &&
      options.arena_block_size < 4096) {  // 4KB minimum
    error_msg << "arena_block_size (" << options.arena_block_size
              << ") is too small. Minimum: 4096 bytes.";
    return Status::InvalidArgument(error_msg.str());
  }

  // Check WAL_ttl_seconds and WAL_size_limit_MB
  if (options.WAL_ttl_seconds > 0 && options.WAL_size_limit_MB > 0) {
    result->warnings.push_back(
        "Both WAL_ttl_seconds and WAL_size_limit_MB are set. "
        "WAL will be deleted if either condition is met.");
  }

  return Status::OK();
}

// Level 2: Semantic Validation - Cross-option dependencies
Status ValidateSemantics(const Options& options, ValidationResult* result) {
  std::ostringstream error_msg;

  // Check: Total memtable memory vs. db_write_buffer_size
  size_t total_memtable_memory =
      options.write_buffer_size * options.max_write_buffer_number;

  if (options.db_write_buffer_size > 0 &&
      total_memtable_memory > options.db_write_buffer_size * 1.5) {
    error_msg << "Memtable budget exceeds db_write_buffer_size:\n"
              << "  Per-CF budget: " << FormatBytes(options.write_buffer_size)
              << " × " << options.max_write_buffer_number << " = "
              << FormatBytes(total_memtable_memory) << "\n"
              << "  Global budget: "
              << FormatBytes(options.db_write_buffer_size) << "\n"
              << "Recommendation: Set db_write_buffer_size >= "
              << FormatBytes(total_memtable_memory);
    return Status::InvalidArgument(error_msg.str());
  }

  // Check: Compression library availability
  if (!IsCompressionSupported(options.compression)) {
    error_msg << "compression=" << GetCompressionName(options.compression)
              << " but RocksDB built without " << GetCompressionName(options.compression)
              << " support.\n"
              << "Rebuild with WITH_" << GetCompressionName(options.compression)
              << "=ON or use " << GetSuggestedCompression() << ".";
    return Status::InvalidArgument(error_msg.str());
  }

  // Check compression_per_level
  for (size_t i = 0; i < options.compression_per_level.size(); ++i) {
    CompressionType level_compression = options.compression_per_level[i];
    if (!IsCompressionSupported(level_compression)) {
      error_msg << "compression_per_level[" << i << "]="
                << GetCompressionName(level_compression)
                << " but RocksDB built without "
                << GetCompressionName(level_compression) << " support.\n"
                << "Use " << GetSuggestedCompression() << " instead.";
      return Status::InvalidArgument(error_msg.str());
    }
  }

  // Check: Block cache size vs. system memory (if block cache is set)
  if (options.table_factory) {
    auto bbto =
        options.table_factory->GetOptions<BlockBasedTableOptions>();
    if (bbto != nullptr && bbto->block_cache) {
      size_t cache_size = bbto->block_cache->GetCapacity();
      size_t system_memory = GetSystemMemory();

      if (cache_size > system_memory * kSystemMemoryUsageThreshold) {
        error_msg << "Block cache (" << FormatBytes(cache_size)
                  << ") exceeds " << (kSystemMemoryUsageThreshold * 100)
                  << "% of system memory (" << FormatBytes(system_memory)
                  << "). Risk of OOM.";
        return Status::InvalidArgument(error_msg.str());
      }
    }
  }

  // Check: Total memory budget (memtables + block cache)
  size_t total_memory_budget = total_memtable_memory;
  if (options.table_factory) {
    auto bbto =
        options.table_factory->GetOptions<BlockBasedTableOptions>();
    if (bbto != nullptr && bbto->block_cache) {
      total_memory_budget += bbto->block_cache->GetCapacity();
    }
  }

  size_t system_memory = GetSystemMemory();
  if (total_memory_budget > system_memory * 0.9) {
    result->warnings.push_back(
        "Total memory budget (memtables + block cache: " +
        FormatBytes(total_memory_budget) +
        ") exceeds 90% of system memory (" + FormatBytes(system_memory) +
        "). Risk of OOM.");
  }

  // Check: FIFO compaction specific validations
  if (options.compaction_style == kCompactionStyleFIFO) {
    if (options.num_levels != 1) {
      error_msg << "FIFO compaction requires num_levels=1 (got "
                << options.num_levels << ").";
      return Status::InvalidArgument(error_msg.str());
    }

    if (options.compaction_options_fifo.max_table_files_size == 0) {
      result->warnings.push_back(
          "FIFO compaction with max_table_files_size=0 will never delete old "
          "files. Database will grow unbounded.");
    }
  }

  // Check: Universal compaction specific validations
  if (options.compaction_style == kCompactionStyleUniversal) {
    if (options.compaction_options_universal.size_ratio < 1) {
      error_msg << "Universal compaction size_ratio ("
                << options.compaction_options_universal.size_ratio
                << ") must be >= 1.";
      return Status::InvalidArgument(error_msg.str());
    }
  }

  // Check: target_file_size_base should be reasonable relative to
  // max_bytes_for_level_base
  if (options.compaction_style == kCompactionStyleLevel &&
      options.max_bytes_for_level_base > 0 &&
      options.target_file_size_base > 0) {
    // Typically max_bytes_for_level_base should be 10-20× target_file_size_base
    if (options.target_file_size_base > options.max_bytes_for_level_base) {
      result->warnings.push_back(
          "target_file_size_base (" +
          FormatBytes(options.target_file_size_base) +
          ") is larger than max_bytes_for_level_base (" +
          FormatBytes(options.max_bytes_for_level_base) +
          "). This is unusual and may cause compaction issues.");
    }
  }

  return Status::OK();
}

// Level 3: Performance Validation - Warnings for suboptimal settings
void ValidatePerformance(const Options& options, ValidationResult* result) {
  // Warning: Small block cache
  if (options.table_factory) {
    auto bbto =
        options.table_factory->GetOptions<BlockBasedTableOptions>();
    if (bbto != nullptr && bbto->block_cache) {
      size_t cache_size = bbto->block_cache->GetCapacity();
      if (cache_size < kMinBlockCacheSize) {
        result->warnings.push_back(
            "WARNING: block_cache_size (" + FormatBytes(cache_size) +
            ") < 128MB may cause high I/O. "
            "Recommended: 512MB - 8GB depending on workload.");
      }
    }

    // Warning: No bloom filter
    if (bbto != nullptr && bbto->filter_policy == nullptr) {
      result->warnings.push_back(
          "WARNING: No bloom filter configured. Point lookups will be slow. "
          "Recommendation: Set filter_policy in BlockBasedTableOptions.");
      result->suggestions.push_back(
          "Add bloom filter: "
          "BlockBasedTableOptions bbto; "
          "bbto.filter_policy.reset(NewBloomFilterPolicy(10));");
    }

    // Warning: Very large block size
    if (bbto != nullptr && bbto->block_size > 64 * 1024) {
      result->warnings.push_back(
          "WARNING: block_size (" + FormatBytes(bbto->block_size) +
          ") > 64KB may reduce compression effectiveness. "
          "Typical: 4KB-16KB.");
    }

    // Warning: Very small block size
    if (bbto != nullptr && bbto->block_size < 1024) {
      result->warnings.push_back(
          "WARNING: block_size (" + FormatBytes(bbto->block_size) +
          ") < 1KB is very small and may cause excessive index overhead.");
    }
  }

  // Warning: Inefficient compaction multiplier
  if (options.compaction_style == kCompactionStyleLevel) {
    if (options.max_bytes_for_level_multiplier < 5 ||
        options.max_bytes_for_level_multiplier > 20) {
      result->warnings.push_back(
          "WARNING: max_bytes_for_level_multiplier (" +
          std::to_string(options.max_bytes_for_level_multiplier) +
          ") is unusual. Typical: 8-12. "
          "Current setting may increase write amplification.");
      result->suggestions.push_back(
          "Consider setting max_bytes_for_level_multiplier to 10 "
          "for balanced write amplification.");
    }
  }

  // Warning: Compression disabled
  if (options.compression == kNoCompression &&
      options.compression_per_level.empty()) {
    result->warnings.push_back(
        "WARNING: Compression is disabled. Database will be 3-5× larger. "
        "Consider enabling LZ4 or Snappy compression for better space "
        "efficiency.");
    result->suggestions.push_back(
        "Enable compression: options.compression = kLZ4Compression;");
  }

  // Warning: Large write buffer with many memtables
  size_t total_memtable = options.write_buffer_size *
                          options.max_write_buffer_number;
  if (total_memtable > 2ULL * kGB) {
    result->warnings.push_back(
        "WARNING: Total memtable budget (" + FormatBytes(total_memtable) +
        ") is very large (>2GB). This may delay flushes and increase "
        "write latency variance.");
  }

  // Warning: Very large target_file_size_base
  if (options.target_file_size_base > 512 * kMB) {
    result->warnings.push_back(
        "WARNING: target_file_size_base (" +
        FormatBytes(options.target_file_size_base) +
        ") is very large (>512MB). Large files may slow down compaction.");
  }

  // Warning: Too few background jobs
  if (options.max_background_jobs > 0 && options.max_background_jobs < 2) {
    result->warnings.push_back(
        "WARNING: max_background_jobs (" +
        std::to_string(options.max_background_jobs) +
        ") is very low. Compaction may not keep up with writes. "
        "Recommended: 4-8 for typical workloads.");
    result->suggestions.push_back(
        "Increase background jobs: options.max_background_jobs = 4;");
  }

  // Warning: No rate limiter on write-heavy workloads
  if (options.rate_limiter == nullptr) {
    result->suggestions.push_back(
        "Consider adding a rate limiter to prevent I/O spikes: "
        "options.rate_limiter = NewGenericRateLimiter(100 * 1024 * 1024);");
  }

  // Warning: atomic_flush disabled with multiple CFs
  if (!options.atomic_flush) {
    result->suggestions.push_back(
        "Consider enabling atomic_flush for consistency across column "
        "families: options.atomic_flush = true;");
  }

  // Warning: Level0 triggers too close together
  if (options.level0_slowdown_writes_trigger > 0 &&
      options.level0_stop_writes_trigger > 0) {
    int gap = options.level0_stop_writes_trigger -
              options.level0_slowdown_writes_trigger;
    if (gap < 4) {
      result->warnings.push_back(
          "WARNING: Gap between level0_slowdown_writes_trigger (" +
          std::to_string(options.level0_slowdown_writes_trigger) +
          ") and level0_stop_writes_trigger (" +
          std::to_string(options.level0_stop_writes_trigger) +
          ") is very small (" + std::to_string(gap) +
          " files). Consider increasing the gap to avoid abrupt write stalls.");
    }
  }
}

// Level 4: System Resource Validation
Status ValidateSystemResources(const Options& options,
                                const std::string& dbpath,
                                ValidationResult* result) {
  std::ostringstream error_msg;

  // Check: Available disk space
  if (!dbpath.empty()) {
    size_t available_disk = 0;
    Status s = GetAvailableDiskSpace(dbpath, &available_disk);

    if (s.ok()) {
      // Estimate max DB size based on memtable size and level structure
      // This is a rough estimate
      size_t estimated_max_db_size = 0;
      if (options.compaction_style == kCompactionStyleLevel) {
        // Rough estimate: sum of all levels
        // Level 0: level0_stop_writes_trigger * target_file_size_base
        // Level 1: max_bytes_for_level_base
        // Level 2+: geometric growth
        estimated_max_db_size = options.max_bytes_for_level_base;
        double level_size = options.max_bytes_for_level_base;
        for (int i = 1; i < options.num_levels && level_size < 100ULL * kGB;
             ++i) {
          level_size *= options.max_bytes_for_level_multiplier;
          estimated_max_db_size += static_cast<size_t>(level_size);
        }
      } else if (options.compaction_style == kCompactionStyleFIFO) {
        estimated_max_db_size =
            options.compaction_options_fifo.max_table_files_size;
      } else {
        // For universal, use a conservative estimate
        estimated_max_db_size = 10ULL * kGB;
      }

      // Need at least 2× estimated size for compaction headroom
      size_t required_disk = estimated_max_db_size * 2;
      if (available_disk < required_disk) {
        error_msg << "Insufficient disk space:\n"
                  << "  Available: " << FormatBytes(available_disk) << "\n"
                  << "  Estimated max DB size: "
                  << FormatBytes(estimated_max_db_size) << "\n"
                  << "  Required (2× for compaction): "
                  << FormatBytes(required_disk) << "\n"
                  << "Recommendation: Free up disk space or reduce "
                     "max_bytes_for_level_base.";
        return Status::InvalidArgument(error_msg.str());
      }

      // Warning if less than 3× headroom
      if (available_disk < estimated_max_db_size * 3) {
        result->warnings.push_back(
            "Low disk space warning: Available (" +
            FormatBytes(available_disk) + ") is less than 3× estimated DB size ("
            + FormatBytes(estimated_max_db_size) +
            "). Monitor disk usage closely.");
      }
    }
    // If GetAvailableDiskSpace fails, we just skip disk validation
  }

  // Check: CPU cores vs. background jobs
  int num_cpus = std::thread::hardware_concurrency();
  if (num_cpus > 0 && options.max_background_jobs > 0) {
    int max_recommended_jobs = num_cpus * kMaxBackgroundJobsMultiplier;
    if (options.max_background_jobs > max_recommended_jobs) {
      error_msg << "max_background_jobs (" << options.max_background_jobs
                << ") > " << kMaxBackgroundJobsMultiplier << "× CPU cores ("
                << num_cpus << "). "
                << "Over-subscription may hurt performance due to context "
                   "switching.";
      return Status::InvalidArgument(error_msg.str());
    }
  }

  return Status::OK();
}

// Main validation implementation
ValidationResult ValidateImpl(const Options& options,
                               const std::string& dbpath,
                               ValidationLevel level) {
  ValidationResult result;

  // Level 1: Syntax Validation
  if (HasValidationLevel(level, ValidationLevel::kSyntax)) {
    Status s = ValidateSyntax(options, &result);
    if (!s.ok()) {
      result.status = s;
      return result;
    }
  }

  // Level 2: Semantic Validation
  if (HasValidationLevel(level, ValidationLevel::kSemantic)) {
    Status s = ValidateSemantics(options, &result);
    if (!s.ok()) {
      result.status = s;
      return result;
    }
  }

  // Level 3: Performance Validation (warnings only)
  if (HasValidationLevel(level, ValidationLevel::kPerformance)) {
    ValidatePerformance(options, &result);
  }

  // Level 4: System Resource Validation
  if (HasValidationLevel(level, ValidationLevel::kSystemResource)) {
    Status s = ValidateSystemResources(options, dbpath, &result);
    if (!s.ok()) {
      result.status = s;
      return result;
    }
  }

  // Run custom validators
  auto validators = GetCustomValidators();
  for (const auto& validator : *validators) {
    Status s = validator.second(options);
    if (!s.ok()) {
      result.status = Status::InvalidArgument(
          "Custom validator '" + validator.first + "' failed: " + s.ToString());
      return result;
    }
  }

  result.status = Status::OK();
  return result;
}

}  // anonymous namespace

// Public API implementations

ValidationResult ConfigValidator::Validate(const Options& options,
                                           ValidationLevel level) {
  return ValidateImpl(options, "", level);
}

ValidationResult ConfigValidator::Validate(const Options& options,
                                           const std::string& dbpath,
                                           ValidationLevel level) {
  return ValidateImpl(options, dbpath, level);
}

ValidationResult ConfigValidator::Validate(const DBOptions& db_options,
                                           const ColumnFamilyOptions& cf_options,
                                           ValidationLevel level) {
  Options options(db_options, cf_options);
  return ValidateImpl(options, "", level);
}

ValidationResult ConfigValidator::Validate(const DBOptions& db_options,
                                           const ColumnFamilyOptions& cf_options,
                                           const std::string& dbpath,
                                           ValidationLevel level) {
  Options options(db_options, cf_options);
  return ValidateImpl(options, dbpath, level);
}

void ConfigValidator::RegisterValidator(
    const std::string& name,
    std::function<Status(const Options&)> validator) {
  auto validators = GetCustomValidators();
  (*validators)[name] = validator;
}

void ConfigValidator::UnregisterValidator(const std::string& name) {
  auto validators = GetCustomValidators();
  validators->erase(name);
}

void ConfigValidator::ClearCustomValidators() {
  auto validators = GetCustomValidators();
  validators->clear();
}

}  // namespace ROCKSDB_NAMESPACE
