//  Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).

#include "rocksdb/config_validator.h"

#include <algorithm>
#include <cstdint>
#include <sstream>
#include <thread>

#include "port/port.h"
#include "rocksdb/compression_type.h"
#include "rocksdb/table.h"
#include "table/block_based/block_based_table_factory.h"
#include "util/compression.h"

#ifdef OS_LINUX
#include <sys/statvfs.h>
#include <sys/sysinfo.h>
#endif

namespace ROCKSDB_NAMESPACE {

namespace {

// Constants for validation thresholds
constexpr size_t kMinBlockCacheSize = 128 * 1024 * 1024;  // 128MB
constexpr size_t kMinWriteBufferSize = 1024 * 1024;       // 1MB
constexpr int kMinLevelMultiplier = 5;
constexpr int kMaxLevelMultiplier = 20;
constexpr int kTypicalMinLevelMultiplier = 8;
constexpr int kTypicalMaxLevelMultiplier = 12;
constexpr double kMaxMemoryUsageRatio = 0.8;  // 80% of system memory
constexpr int kCPUOversubscriptionFactor = 2;

std::string SizeToString(size_t size) {
  std::ostringstream oss;
  if (size >= 1024 * 1024 * 1024) {
    oss << (size / (1024 * 1024 * 1024)) << "GB";
  } else if (size >= 1024 * 1024) {
    oss << (size / (1024 * 1024)) << "MB";
  } else if (size >= 1024) {
    oss << (size / 1024) << "KB";
  } else {
    oss << size << " bytes";
  }
  return oss.str();
}

}  // anonymous namespace

// Static member for custom validators
std::vector<std::pair<std::string, std::function<Status(const Options&)>>>&
ConfigValidator::GetCustomValidators() {
  static std::vector<std::pair<std::string,
                                 std::function<Status(const Options&)>>>
      validators;
  return validators;
}

// Public API implementations

ValidationResult ConfigValidator::Validate(const Options& options,
                                            ValidationLevel level) {
  DBOptions db_options(options);
  ColumnFamilyOptions cf_options(options);
  return Validate(db_options, cf_options, "", level);
}

ValidationResult ConfigValidator::Validate(const DBOptions& db_options,
                                            const ColumnFamilyOptions& cf_options,
                                            ValidationLevel level) {
  return Validate(db_options, cf_options, "", level);
}

ValidationResult ConfigValidator::Validate(const Options& options,
                                            const std::string& dbpath,
                                            ValidationLevel level) {
  DBOptions db_options(options);
  ColumnFamilyOptions cf_options(options);
  return Validate(db_options, cf_options, dbpath, level);
}

ValidationResult ConfigValidator::Validate(const DBOptions& db_options,
                                            const ColumnFamilyOptions& cf_options,
                                            const std::string& dbpath,
                                            ValidationLevel level) {
  ValidationResult result;

  // Run syntax validation
  if (HasLevel(level, ValidationLevel::kSyntax)) {
    auto syntax_result = ValidateSyntax(db_options, cf_options);
    if (!syntax_result.status.ok()) {
      return syntax_result;
    }
    result.warnings.insert(result.warnings.end(),
                            syntax_result.warnings.begin(),
                            syntax_result.warnings.end());
  }

  // Run semantic validation
  if (HasLevel(level, ValidationLevel::kSemantic)) {
    auto semantic_result = ValidateSemantics(db_options, cf_options);
    if (!semantic_result.status.ok()) {
      return semantic_result;
    }
    result.warnings.insert(result.warnings.end(),
                            semantic_result.warnings.begin(),
                            semantic_result.warnings.end());
  }

  // Run performance validation (warnings only)
  if (HasLevel(level, ValidationLevel::kPerformance)) {
    AddPerformanceWarnings(db_options, cf_options, result);
  }

  // Run system resource validation
  if (HasLevel(level, ValidationLevel::kSystemResource) && !dbpath.empty()) {
    auto resource_result =
        ValidateSystemResources(db_options, cf_options, dbpath);
    if (!resource_result.status.ok()) {
      return resource_result;
    }
    result.warnings.insert(result.warnings.end(),
                            resource_result.warnings.begin(),
                            resource_result.warnings.end());
  }

  // Run custom validators
  for (const auto& validator_pair : GetCustomValidators()) {
    Options combined_options(db_options, cf_options);
    Status s = validator_pair.second(combined_options);
    if (!s.ok()) {
      result.status = s;
      return result;
    }
  }

  return result;
}

void ConfigValidator::RegisterValidator(
    const std::string& name, std::function<Status(const Options&)> validator) {
  GetCustomValidators().emplace_back(name, validator);
}

void ConfigValidator::ClearCustomValidators() {
  GetCustomValidators().clear();
}

// Syntax validation

ValidationResult ConfigValidator::ValidateSyntax(
    const DBOptions& db_options, const ColumnFamilyOptions& cf_options) {
  ValidationResult result;

  // Validate write buffer configuration
  Status s = ValidateWriteBufferConfig(db_options, cf_options);
  if (!s.ok()) {
    result.status = s;
    return result;
  }

  // Validate compaction triggers
  s = ValidateCompactionTriggers(cf_options);
  if (!s.ok()) {
    result.status = s;
    return result;
  }

  // Validate level compaction configuration
  if (cf_options.compaction_style == kCompactionStyleLevel) {
    s = ValidateLevelCompactionConfig(cf_options);
    if (!s.ok()) {
      result.status = s;
      return result;
    }
  }

  // Validate background jobs
  s = ValidateBackgroundJobs(db_options);
  if (!s.ok()) {
    result.status = s;
    return result;
  }

  return result;
}

// Semantic validation

ValidationResult ConfigValidator::ValidateSemantics(
    const DBOptions& db_options, const ColumnFamilyOptions& cf_options) {
  ValidationResult result;

  // Validate memory budget
  Status s = ValidateMemoryBudget(db_options, cf_options);
  if (!s.ok()) {
    result.status = s;
    return result;
  }

  // Validate compression support
  s = ValidateCompressionSupport(cf_options);
  if (!s.ok()) {
    result.status = s;
    return result;
  }

  return result;
}

// Performance validation (warnings)

void ConfigValidator::AddPerformanceWarnings(
    const DBOptions& db_options, const ColumnFamilyOptions& cf_options,
    ValidationResult& result) {
  // Warning: Small block cache
  auto* table_factory = cf_options.table_factory.get();
  if (table_factory != nullptr) {
    auto* bbto =
        table_factory->GetOptions<BlockBasedTableOptions>();
    if (bbto != nullptr && bbto->block_cache) {
      size_t cache_size = bbto->block_cache->GetCapacity();
      if (cache_size < kMinBlockCacheSize) {
        std::ostringstream oss;
        oss << "WARNING: block_cache_size (" << SizeToString(cache_size)
            << ") is less than " << SizeToString(kMinBlockCacheSize)
            << ". This may cause high I/O. Recommended: 512MB - 8GB depending "
               "on workload.";
        result.warnings.push_back(oss.str());
      }
    } else if (bbto != nullptr && !bbto->no_block_cache &&
               bbto->block_cache == nullptr) {
      result.warnings.push_back(
          "WARNING: No block cache configured. This will result in very high "
          "I/O. "
          "Recommendation: Set table_options.block_cache or use default.");
    }

    // Warning: No bloom filter
    if (bbto != nullptr && !bbto->filter_policy) {
      result.warnings.push_back(
          "WARNING: No bloom filter configured. Point lookups will be slow. "
          "Recommendation: Set table_options.filter_policy = "
          "NewBloomFilterPolicy(10)");
    }
  }

  // Warning: Inefficient compaction multiplier (level compaction only)
  if (cf_options.compaction_style == kCompactionStyleLevel) {
    int multiplier = cf_options.max_bytes_for_level_multiplier;
    if (multiplier < kMinLevelMultiplier || multiplier > kMaxLevelMultiplier) {
      std::ostringstream oss;
      oss << "WARNING: max_bytes_for_level_multiplier (" << multiplier
          << ") is unusual. Typical range: " << kTypicalMinLevelMultiplier
          << "-" << kTypicalMaxLevelMultiplier
          << ". Current setting may increase write amplification.";
      result.warnings.push_back(oss.str());
    }
  }

  // Warning: Too many background jobs
  if (db_options.max_background_jobs > 0) {
    int cpu_cores = GetCPUCores();
    if (db_options.max_background_jobs >
        cpu_cores * kCPUOversubscriptionFactor) {
      std::ostringstream oss;
      oss << "WARNING: max_background_jobs (" << db_options.max_background_jobs
          << ") exceeds " << kCPUOversubscriptionFactor << "x CPU cores ("
          << cpu_cores
          << "). Over-subscription may hurt performance. "
             "Recommendation: Set to "
          << cpu_cores << "-" << (cpu_cores * kCPUOversubscriptionFactor);
      result.warnings.push_back(oss.str());
    }
  }

  // Warning: Compression disabled on potentially large database
  if (cf_options.compression == kNoCompression &&
      cf_options.bottommost_compression == kNoCompression) {
    result.warnings.push_back(
        "WARNING: Compression is completely disabled (compression = "
        "kNoCompression). "
        "Database will be 3-5x larger than with compression enabled. "
        "Recommendation: Enable at least bottommost_compression (e.g., "
        "kZSTD).");
  }

  // Warning: No rate limiter with potentially high write throughput
  if (db_options.rate_limiter == nullptr &&
      cf_options.write_buffer_size > 256 * 1024 * 1024) {
    result.suggestions.push_back(
        "SUGGESTION: Consider using a rate limiter for high write throughput "
        "workloads to prevent I/O spikes. See DBOptions::rate_limiter.");
  }

  // Warning: Small write buffer
  if (cf_options.write_buffer_size < kMinWriteBufferSize) {
    std::ostringstream oss;
    oss << "WARNING: write_buffer_size (" << SizeToString(cf_options.write_buffer_size)
        << ") is very small. This may cause frequent flushes and high write "
           "amplification. "
        << "Recommendation: Use at least " << SizeToString(kMinWriteBufferSize);
    result.warnings.push_back(oss.str());
  }
}

// System resource validation

ValidationResult ConfigValidator::ValidateSystemResources(
    const DBOptions& db_options, const ColumnFamilyOptions& cf_options,
    const std::string& dbpath) {
  ValidationResult result;

  // Validate memory budget against system memory
  size_t system_memory = GetSystemMemory();
  if (system_memory > 0) {
    size_t total_memory_budget = 0;

    // Calculate memtable budget
    size_t memtable_budget = cf_options.write_buffer_size *
                              cf_options.max_write_buffer_number;
    total_memory_budget += memtable_budget;

    // Calculate block cache budget
    auto* table_factory = cf_options.table_factory.get();
    if (table_factory != nullptr) {
      auto* bbto =
          table_factory->GetOptions<BlockBasedTableOptions>();
      if (bbto != nullptr && bbto->block_cache) {
        total_memory_budget += bbto->block_cache->GetCapacity();
      }
    }

    // Check if total budget exceeds system memory
    if (total_memory_budget > system_memory * kMaxMemoryUsageRatio) {
      std::ostringstream oss;
      oss << "Total memory budget (" << SizeToString(total_memory_budget)
          << ") exceeds " << (kMaxMemoryUsageRatio * 100)
          << "% of system memory (" << SizeToString(system_memory)
          << "). Risk of OOM. "
          << "Recommendation: Reduce write_buffer_size, max_write_buffer_number, "
             "or block_cache_size.";
      result.status = Status::InvalidArgument(oss.str());
      return result;
    }
  }

  // Validate disk space if path is provided
  if (!dbpath.empty()) {
    size_t available_disk = GetAvailableDiskSpace(dbpath);
    if (available_disk > 0) {
      // Estimate max DB size based on memtable and level configuration
      size_t estimated_max_size = 0;
      if (cf_options.compaction_style == kCompactionStyleLevel) {
        // Rough estimate: sum of all level sizes
        size_t level0_size =
            cf_options.write_buffer_size * cf_options.level0_file_num_compaction_trigger * 2;
        size_t max_level_size = cf_options.max_bytes_for_level_base;
        for (int i = 1; i < cf_options.num_levels; ++i) {
          max_level_size *= cf_options.max_bytes_for_level_multiplier;
        }
        estimated_max_size = level0_size + max_level_size;
      } else {
        // Universal compaction: more conservative estimate
        estimated_max_size =
            cf_options.write_buffer_size * cf_options.max_write_buffer_number * 100;
      }

      // Require at least 2x the estimated size for compaction overhead
      if (available_disk < estimated_max_size * 2) {
        std::ostringstream oss;
        oss << "Insufficient disk space. Available: "
            << SizeToString(available_disk)
            << ", Estimated max DB size: " << SizeToString(estimated_max_size)
            << ". Recommendation: Free up disk space or reduce "
               "max_bytes_for_level_base.";
        result.status = Status::InvalidArgument(oss.str());
        return result;
      }
    }
  }

  return result;
}

// Helper validation methods

Status ConfigValidator::ValidateWriteBufferConfig(
    const DBOptions& db_options, const ColumnFamilyOptions& cf_options) {
  // Validate write_buffer_size > 0
  if (cf_options.write_buffer_size == 0) {
    return Status::InvalidArgument(
        "write_buffer_size must be > 0 (got 0). "
        "Did you mean to use default (64MB)?");
  }

  // Validate max_write_buffer_number > 0
  if (cf_options.max_write_buffer_number == 0) {
    return Status::InvalidArgument(
        "max_write_buffer_number must be > 0 (got 0). "
        "This controls the number of memtables to buffer.");
  }

  // Validate min_write_buffer_number_to_merge
  if (cf_options.min_write_buffer_number_to_merge >
      cf_options.max_write_buffer_number) {
    std::ostringstream oss;
    oss << "min_write_buffer_number_to_merge ("
        << cf_options.min_write_buffer_number_to_merge
        << ") must be <= max_write_buffer_number ("
        << cf_options.max_write_buffer_number << ").";
    return Status::InvalidArgument(oss.str());
  }

  return Status::OK();
}

Status ConfigValidator::ValidateCompactionTriggers(
    const ColumnFamilyOptions& cf_options) {
  // Validate level0_file_num_compaction_trigger >= 0
  // (0 means no L0 compaction, which is valid but unusual)
  if (cf_options.level0_file_num_compaction_trigger < 0) {
    return Status::InvalidArgument(
        "level0_file_num_compaction_trigger must be >= 0 (got " +
        std::to_string(cf_options.level0_file_num_compaction_trigger) + ").");
  }

  // Validate level0_slowdown_writes_trigger > level0_file_num_compaction_trigger
  if (cf_options.level0_slowdown_writes_trigger > 0 &&
      cf_options.level0_slowdown_writes_trigger <=
          cf_options.level0_file_num_compaction_trigger) {
    std::ostringstream oss;
    oss << "level0_slowdown_writes_trigger ("
        << cf_options.level0_slowdown_writes_trigger
        << ") must be > level0_file_num_compaction_trigger ("
        << cf_options.level0_file_num_compaction_trigger
        << "). Otherwise writes slow down before compaction can start.";
    return Status::InvalidArgument(oss.str());
  }

  // Validate level0_stop_writes_trigger > level0_slowdown_writes_trigger
  if (cf_options.level0_stop_writes_trigger > 0 &&
      cf_options.level0_slowdown_writes_trigger > 0 &&
      cf_options.level0_stop_writes_trigger <=
          cf_options.level0_slowdown_writes_trigger) {
    std::ostringstream oss;
    oss << "level0_stop_writes_trigger ("
        << cf_options.level0_stop_writes_trigger
        << ") must be > level0_slowdown_writes_trigger ("
        << cf_options.level0_slowdown_writes_trigger << ").";
    return Status::InvalidArgument(oss.str());
  }

  // Validate level0_stop_writes_trigger > level0_file_num_compaction_trigger
  if (cf_options.level0_stop_writes_trigger > 0 &&
      cf_options.level0_stop_writes_trigger <=
          cf_options.level0_file_num_compaction_trigger) {
    std::ostringstream oss;
    oss << "level0_stop_writes_trigger ("
        << cf_options.level0_stop_writes_trigger
        << ") must be > level0_file_num_compaction_trigger ("
        << cf_options.level0_file_num_compaction_trigger
        << "). Otherwise writes stall before compaction starts.";
    return Status::InvalidArgument(oss.str());
  }

  return Status::OK();
}

Status ConfigValidator::ValidateCompressionSupport(
    const ColumnFamilyOptions& cf_options) {
  // Check main compression
  if (!IsCompressionSupported(cf_options.compression)) {
    std::ostringstream oss;
    oss << "Compression type " << static_cast<int>(cf_options.compression)
        << " is not supported in this build. "
        << "Rebuild with the appropriate compression library or use a "
           "different compression type.";
    return Status::InvalidArgument(oss.str());
  }

  // Check bottommost compression
  if (cf_options.bottommost_compression != kDisableCompressionOption &&
      !IsCompressionSupported(cf_options.bottommost_compression)) {
    std::ostringstream oss;
    oss << "Bottommost compression type "
        << static_cast<int>(cf_options.bottommost_compression)
        << " is not supported in this build. "
        << "Rebuild with the appropriate compression library or use a "
           "different compression type.";
    return Status::InvalidArgument(oss.str());
  }

  // Check compression_per_level
  for (size_t i = 0; i < cf_options.compression_per_level.size(); ++i) {
    if (!IsCompressionSupported(cf_options.compression_per_level[i])) {
      std::ostringstream oss;
      oss << "Compression type "
          << static_cast<int>(cf_options.compression_per_level[i])
          << " for level " << i << " is not supported in this build. "
          << "Rebuild with the appropriate compression library or use a "
             "different compression type.";
      return Status::InvalidArgument(oss.str());
    }
  }

  return Status::OK();
}

Status ConfigValidator::ValidateLevelCompactionConfig(
    const ColumnFamilyOptions& cf_options) {
  // Validate max_bytes_for_level_base > 0
  if (cf_options.max_bytes_for_level_base == 0) {
    return Status::InvalidArgument(
        "max_bytes_for_level_base must be > 0 for level compaction style "
        "(got 0). "
        "This controls the size of level 1.");
  }

  // Validate target_file_size_base > 0
  if (cf_options.target_file_size_base == 0) {
    return Status::InvalidArgument(
        "target_file_size_base must be > 0 (got 0). "
        "This controls the target size of SST files.");
  }

  // Validate max_bytes_for_level_multiplier > 1
  if (cf_options.max_bytes_for_level_multiplier <= 1) {
    std::ostringstream oss;
    oss << "max_bytes_for_level_multiplier must be > 1 (got "
        << cf_options.max_bytes_for_level_multiplier
        << "). This controls the size ratio between levels.";
    return Status::InvalidArgument(oss.str());
  }

  // Validate num_levels > 0
  if (cf_options.num_levels <= 0) {
    return Status::InvalidArgument(
        "num_levels must be > 0 (got " +
        std::to_string(cf_options.num_levels) + ").");
  }

  return Status::OK();
}

Status ConfigValidator::ValidateMemoryBudget(
    const DBOptions& db_options, const ColumnFamilyOptions& cf_options) {
  // Check if db_write_buffer_size is set
  if (db_options.db_write_buffer_size > 0) {
    // Calculate per-CF memtable budget
    size_t total_memtable_memory =
        cf_options.write_buffer_size * cf_options.max_write_buffer_number;

    // Allow 50% overage since db_write_buffer_size is a soft limit
    if (total_memtable_memory > db_options.db_write_buffer_size * 1.5) {
      std::ostringstream oss;
      oss << "Memtable budget exceeds db_write_buffer_size:\n"
          << "  Per-CF budget: " << SizeToString(cf_options.write_buffer_size)
          << " × " << cf_options.max_write_buffer_number << " = "
          << SizeToString(total_memtable_memory) << "\n"
          << "  Global budget: "
          << SizeToString(db_options.db_write_buffer_size) << "\n"
          << "Recommendation: Increase db_write_buffer_size to at least "
          << SizeToString(total_memtable_memory)
          << " or reduce write_buffer_size/max_write_buffer_number.";
      return Status::InvalidArgument(oss.str());
    }
  }

  return Status::OK();
}

Status ConfigValidator::ValidateBackgroundJobs(const DBOptions& db_options) {
  // Validate max_background_jobs
  if (db_options.max_background_jobs < -1) {
    return Status::InvalidArgument(
        "max_background_jobs must be >= -1 (got " +
        std::to_string(db_options.max_background_jobs) + ").");
  }

  // If using deprecated options, validate them too
  if (db_options.max_background_compactions < -1) {
    return Status::InvalidArgument(
        "max_background_compactions must be >= -1 (got " +
        std::to_string(db_options.max_background_compactions) + ").");
  }

  if (db_options.max_background_flushes < -1) {
    return Status::InvalidArgument(
        "max_background_flushes must be >= -1 (got " +
        std::to_string(db_options.max_background_flushes) + ").");
  }

  return Status::OK();
}

// Compression support checks

bool ConfigValidator::IsCompressionSupported(CompressionType type) {
  if (type == kNoCompression || type == kDisableCompressionOption) {
    return true;
  }

  // Use the compression library's support check
  return CompressionTypeSupported(type);
}

// System information

size_t ConfigValidator::GetSystemMemory() {
#ifdef OS_LINUX
  struct sysinfo info;
  if (sysinfo(&info) == 0) {
    return info.totalram * info.mem_unit;
  }
#endif
  return 0;  // Unable to determine
}

int ConfigValidator::GetCPUCores() {
  int cores = static_cast<int>(std::thread::hardware_concurrency());
  return cores > 0 ? cores : 1;  // Default to 1 if unable to determine
}

size_t ConfigValidator::GetAvailableDiskSpace(const std::string& path) {
#ifdef OS_LINUX
  struct statvfs stat;
  if (statvfs(path.c_str(), &stat) == 0) {
    return stat.f_bavail * stat.f_frsize;
  }
#endif
  return 0;  // Unable to determine
}

}  // namespace ROCKSDB_NAMESPACE
