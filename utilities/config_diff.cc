// Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).

#include "rocksdb/utilities/config_diff.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <set>
#include <sstream>

#include "rocksdb/convenience.h"
#include "rocksdb/utilities/options_util.h"

namespace ROCKSDB_NAMESPACE {

namespace {

// Critical options that can cause write stalls or data issues
const std::set<std::string> kCriticalOptions = {
    "level0_stop_writes_trigger",
    "level0_slowdown_writes_trigger",
    "hard_pending_compaction_bytes_limit",
    "soft_pending_compaction_bytes_limit",
    "max_write_buffer_number",
    "disable_auto_compactions",
};

// Warning-level options that impact performance
const std::set<std::string> kWarningOptions = {
    "write_buffer_size",
    "max_bytes_for_level_base",
    "max_bytes_for_level_multiplier",
    "target_file_size_base",
    "target_file_size_multiplier",
    "compression",
    "bottommost_compression",
    "max_background_jobs",
    "max_background_compactions",
    "max_background_flushes",
    "bloom_locality",
    "memtable_prefix_bloom_size_ratio",
};

// Convert various types to string for comparison
template <typename T>
std::string ToString(const T& value) {
  std::ostringstream oss;
  oss << value;
  return oss.str();
}

std::string ToString(bool value) { return value ? "true" : "false"; }

std::string ToString(CompressionType type) {
  switch (type) {
    case kNoCompression:
      return "kNoCompression";
    case kSnappyCompression:
      return "kSnappyCompression";
    case kZlibCompression:
      return "kZlibCompression";
    case kBZip2Compression:
      return "kBZip2Compression";
    case kLZ4Compression:
      return "kLZ4Compression";
    case kLZ4HCCompression:
      return "kLZ4HCCompression";
    case kXpressCompression:
      return "kXpressCompression";
    case kZSTD:
      return "kZSTD";
    default:
      return "Unknown";
  }
}

std::string ToString(CompactionStyle style) {
  switch (style) {
    case kCompactionStyleLevel:
      return "kCompactionStyleLevel";
    case kCompactionStyleUniversal:
      return "kCompactionStyleUniversal";
    case kCompactionStyleFIFO:
      return "kCompactionStyleFIFO";
    case kCompactionStyleNone:
      return "kCompactionStyleNone";
    default:
      return "Unknown";
  }
}

// Classify severity based on option name and values
ConfigDifference::Severity ClassifySeverity(const std::string& option_name,
                                            const std::string& value_a,
                                            const std::string& value_b) {
  if (kCriticalOptions.count(option_name)) {
    return ConfigDifference::Severity::kCritical;
  }

  if (kWarningOptions.count(option_name)) {
    return ConfigDifference::Severity::kWarning;
  }

  return ConfigDifference::Severity::kInfo;
}

// Generate explanation for the difference
std::string GenerateExplanation(const std::string& option_name,
                                const std::string& value_a,
                                const std::string& value_b,
                                ConfigDifference::Severity severity) {
  std::ostringstream oss;

  if (option_name == "level0_stop_writes_trigger") {
    int val_a = std::atoi(value_a.c_str());
    int val_b = std::atoi(value_b.c_str());
    if (val_a < val_b) {
      oss << "Config A has LOWER stop trigger (" << val_a << " vs " << val_b
          << "), likely to experience more write stalls";
    } else {
      oss << "Config B has LOWER stop trigger (" << val_b << " vs " << val_a
          << "), likely to experience more write stalls";
    }
  } else if (option_name == "write_buffer_size") {
    int64_t val_a = std::atoll(value_a.c_str());
    int64_t val_b = std::atoll(value_b.c_str());
    double ratio = static_cast<double>(std::max(val_a, val_b)) /
                   static_cast<double>(std::min(val_a, val_b));
    if (ratio >= 2.0) {
      oss << "Write buffer sizes differ by " << std::fixed
          << std::setprecision(1) << ratio
          << "x, leading to different flush frequencies and write amplification";
    } else {
      oss << "Write buffer sizes differ, may impact flush frequency";
    }
  } else if (option_name == "max_background_jobs") {
    oss << "Different background parallelism levels may be appropriate for "
           "different machine sizes";
  } else if (option_name == "compression" ||
             option_name == "bottommost_compression") {
    oss << "Compression settings differ, impacting CPU usage and disk space";
  } else if (option_name == "disable_auto_compactions") {
    oss << "Auto compaction settings differ - this is a critical operational "
           "setting";
  } else {
    // Generic explanation
    if (severity == ConfigDifference::Severity::kCritical) {
      oss << "Critical configuration mismatch that may cause issues";
    } else if (severity == ConfigDifference::Severity::kWarning) {
      oss << "Configuration difference with potential performance impact";
    } else {
      oss << "Minor configuration difference";
    }
  }

  return oss.str();
}

// Generate recommendation for the difference
std::string GenerateRecommendation(const std::string& option_name,
                                   const std::string& value_a,
                                   const std::string& value_b) {
  std::ostringstream oss;

  if (option_name == "level0_stop_writes_trigger") {
    int val_a = std::atoi(value_a.c_str());
    int val_b = std::atoi(value_b.c_str());
    int max_val = std::max(val_a, val_b);
    oss << "Consider aligning to " << max_val
        << " to reduce write stall frequency";
  } else if (option_name == "level0_slowdown_writes_trigger") {
    int val_a = std::atoi(value_a.c_str());
    int val_b = std::atoi(value_b.c_str());
    int max_val = std::max(val_a, val_b);
    oss << "Consider aligning to " << max_val
        << " for consistent slowdown behavior";
  } else if (option_name == "write_buffer_size") {
    oss << "Align write buffer sizes unless different workload "
           "characteristics justify the difference";
  } else if (option_name == "disable_auto_compactions") {
    oss << "Ensure auto compaction settings match unless intentionally "
           "different for testing";
  } else if (option_name == "max_background_jobs") {
    oss << "Verify that the difference is intentional based on hardware "
           "capacity";
  } else {
    oss << "Review whether this difference is intentional";
  }

  return oss.str();
}

// Add a difference to the vector if values differ
template <typename T>
void CompareOption(const std::string& option_name, const T& value_a,
                   const T& value_b,
                   std::vector<ConfigDifference>* diffs) {
  std::string str_a = ToString(value_a);
  std::string str_b = ToString(value_b);

  if (str_a != str_b) {
    ConfigDifference diff(option_name, str_a, str_b);
    diff.severity = ClassifySeverity(option_name, str_a, str_b);
    diff.explanation = GenerateExplanation(option_name, str_a, str_b,
                                           diff.severity);
    diff.recommendation = GenerateRecommendation(option_name, str_a, str_b);
    diffs->push_back(diff);
  }
}

// Escape special characters for JSON
std::string JsonEscape(const std::string& str) {
  std::ostringstream oss;
  for (char c : str) {
    switch (c) {
      case '"':
        oss << "\\\"";
        break;
      case '\\':
        oss << "\\\\";
        break;
      case '\b':
        oss << "\\b";
        break;
      case '\f':
        oss << "\\f";
        break;
      case '\n':
        oss << "\\n";
        break;
      case '\r':
        oss << "\\r";
        break;
      case '\t':
        oss << "\\t";
        break;
      default:
        oss << c;
    }
  }
  return oss.str();
}

// Escape special characters for HTML
std::string HtmlEscape(const std::string& str) {
  std::ostringstream oss;
  for (char c : str) {
    switch (c) {
      case '&':
        oss << "&amp;";
        break;
      case '<':
        oss << "&lt;";
        break;
      case '>':
        oss << "&gt;";
        break;
      case '"':
        oss << "&quot;";
        break;
      case '\'':
        oss << "&#39;";
        break;
      default:
        oss << c;
    }
  }
  return oss.str();
}

std::string SeverityToString(ConfigDifference::Severity severity) {
  switch (severity) {
    case ConfigDifference::Severity::kCritical:
      return "CRITICAL";
    case ConfigDifference::Severity::kWarning:
      return "WARNING";
    case ConfigDifference::Severity::kInfo:
      return "INFO";
    default:
      return "UNKNOWN";
  }
}

}  // anonymous namespace

// Load configuration from OPTIONS file
Status ConfigDiff::LoadConfig(const ConfigOptions& config_options,
                              const std::string& options_file_path,
                              DBOptions* db_options,
                              std::vector<ColumnFamilyDescriptor>* cf_descs) {
  return LoadOptionsFromFile(config_options, options_file_path, db_options,
                             cf_descs);
}

Status ConfigDiff::LoadConfig(const std::string& options_file_path,
                              DBOptions* db_options,
                              std::vector<ColumnFamilyDescriptor>* cf_descs) {
  ConfigOptions config_options;
  config_options.ignore_unknown_options = true;
  return LoadConfig(config_options, options_file_path, db_options, cf_descs);
}

// Compare DBOptions
std::vector<ConfigDifference> ConfigDiff::CompareDBOptions(
    const DBOptions& a, const DBOptions& b) {
  std::vector<ConfigDifference> diffs;

  // Compare critical DB options
  CompareOption("create_if_missing", a.create_if_missing, b.create_if_missing,
                &diffs);
  CompareOption("error_if_exists", a.error_if_exists, b.error_if_exists,
                &diffs);
  CompareOption("paranoid_checks", a.paranoid_checks, b.paranoid_checks,
                &diffs);
  CompareOption("max_open_files", a.max_open_files, b.max_open_files, &diffs);
  CompareOption("max_file_opening_threads", a.max_file_opening_threads,
                b.max_file_opening_threads, &diffs);
  CompareOption("max_background_jobs", a.max_background_jobs,
                b.max_background_jobs, &diffs);
  CompareOption("max_background_compactions", a.max_background_compactions,
                b.max_background_compactions, &diffs);
  CompareOption("max_background_flushes", a.max_background_flushes,
                b.max_background_flushes, &diffs);
  CompareOption("max_subcompactions", a.max_subcompactions, b.max_subcompactions,
                &diffs);
  CompareOption("max_log_file_size", a.max_log_file_size, b.max_log_file_size,
                &diffs);
  CompareOption("log_file_time_to_roll", a.log_file_time_to_roll,
                b.log_file_time_to_roll, &diffs);
  CompareOption("keep_log_file_num", a.keep_log_file_num, b.keep_log_file_num,
                &diffs);
  CompareOption("recycle_log_file_num", a.recycle_log_file_num,
                b.recycle_log_file_num, &diffs);
  CompareOption("max_manifest_file_size", a.max_manifest_file_size,
                b.max_manifest_file_size, &diffs);
  CompareOption("table_cache_numshardbits", a.table_cache_numshardbits,
                b.table_cache_numshardbits, &diffs);
  CompareOption("WAL_ttl_seconds", a.WAL_ttl_seconds, b.WAL_ttl_seconds,
                &diffs);
  CompareOption("WAL_size_limit_MB", a.WAL_size_limit_MB, b.WAL_size_limit_MB,
                &diffs);
  CompareOption("manifest_preallocation_size", a.manifest_preallocation_size,
                b.manifest_preallocation_size, &diffs);
  CompareOption("allow_mmap_reads", a.allow_mmap_reads, b.allow_mmap_reads,
                &diffs);
  CompareOption("allow_mmap_writes", a.allow_mmap_writes, b.allow_mmap_writes,
                &diffs);
  CompareOption("use_direct_reads", a.use_direct_reads, b.use_direct_reads,
                &diffs);
  CompareOption("use_direct_io_for_flush_and_compaction",
                a.use_direct_io_for_flush_and_compaction,
                b.use_direct_io_for_flush_and_compaction, &diffs);
  CompareOption("allow_fallocate", a.allow_fallocate, b.allow_fallocate,
                &diffs);
  CompareOption("is_fd_close_on_exec", a.is_fd_close_on_exec,
                b.is_fd_close_on_exec, &diffs);
  CompareOption("stats_dump_period_sec", a.stats_dump_period_sec,
                b.stats_dump_period_sec, &diffs);
  CompareOption("stats_persist_period_sec", a.stats_persist_period_sec,
                b.stats_persist_period_sec, &diffs);
  CompareOption("advise_random_on_open", a.advise_random_on_open,
                b.advise_random_on_open, &diffs);
  CompareOption("db_write_buffer_size", a.db_write_buffer_size,
                b.db_write_buffer_size, &diffs);
  CompareOption("write_buffer_manager", a.write_buffer_manager != nullptr,
                b.write_buffer_manager != nullptr, &diffs);
  CompareOption("bytes_per_sync", a.bytes_per_sync, b.bytes_per_sync, &diffs);
  CompareOption("wal_bytes_per_sync", a.wal_bytes_per_sync,
                b.wal_bytes_per_sync, &diffs);
  CompareOption("strict_bytes_per_sync", a.strict_bytes_per_sync,
                b.strict_bytes_per_sync, &diffs);
  CompareOption("writable_file_max_buffer_size",
                a.writable_file_max_buffer_size,
                b.writable_file_max_buffer_size, &diffs);
  CompareOption("enable_pipelined_write", a.enable_pipelined_write,
                b.enable_pipelined_write, &diffs);
  CompareOption("unordered_write", a.unordered_write, b.unordered_write,
                &diffs);
  CompareOption("allow_concurrent_memtable_write",
                a.allow_concurrent_memtable_write,
                b.allow_concurrent_memtable_write, &diffs);
  CompareOption("enable_write_thread_adaptive_yield",
                a.enable_write_thread_adaptive_yield,
                b.enable_write_thread_adaptive_yield, &diffs);
  CompareOption("skip_stats_update_on_db_open", a.skip_stats_update_on_db_open,
                b.skip_stats_update_on_db_open, &diffs);
  CompareOption("skip_checking_sst_file_sizes_on_db_open",
                a.skip_checking_sst_file_sizes_on_db_open,
                b.skip_checking_sst_file_sizes_on_db_open, &diffs);
  CompareOption("wal_recovery_mode", static_cast<int>(a.wal_recovery_mode),
                static_cast<int>(b.wal_recovery_mode), &diffs);
  CompareOption("allow_2pc", a.allow_2pc, b.allow_2pc, &diffs);
  CompareOption("avoid_flush_during_recovery", a.avoid_flush_during_recovery,
                b.avoid_flush_during_recovery, &diffs);
  CompareOption("avoid_flush_during_shutdown", a.avoid_flush_during_shutdown,
                b.avoid_flush_during_shutdown, &diffs);

  return diffs;
}

// Compare ColumnFamilyOptions
std::vector<ConfigDifference> ConfigDiff::CompareColumnFamilyOptions(
    const ColumnFamilyOptions& a, const ColumnFamilyOptions& b) {
  std::vector<ConfigDifference> diffs;

  // Compare critical column family options
  CompareOption("write_buffer_size", a.write_buffer_size, b.write_buffer_size,
                &diffs);
  CompareOption("max_write_buffer_number", a.max_write_buffer_number,
                b.max_write_buffer_number, &diffs);
  CompareOption("min_write_buffer_number_to_merge",
                a.min_write_buffer_number_to_merge,
                b.min_write_buffer_number_to_merge, &diffs);
  CompareOption("max_write_buffer_size_to_maintain",
                a.max_write_buffer_size_to_maintain,
                b.max_write_buffer_size_to_maintain, &diffs);
  CompareOption("compression", a.compression, b.compression, &diffs);
  CompareOption("bottommost_compression", a.bottommost_compression,
                b.bottommost_compression, &diffs);
  CompareOption("num_levels", a.num_levels, b.num_levels, &diffs);
  CompareOption("level0_file_num_compaction_trigger",
                a.level0_file_num_compaction_trigger,
                b.level0_file_num_compaction_trigger, &diffs);
  CompareOption("level0_slowdown_writes_trigger",
                a.level0_slowdown_writes_trigger,
                b.level0_slowdown_writes_trigger, &diffs);
  CompareOption("level0_stop_writes_trigger", a.level0_stop_writes_trigger,
                b.level0_stop_writes_trigger, &diffs);
  CompareOption("target_file_size_base", a.target_file_size_base,
                b.target_file_size_base, &diffs);
  CompareOption("target_file_size_multiplier", a.target_file_size_multiplier,
                b.target_file_size_multiplier, &diffs);
  CompareOption("max_bytes_for_level_base", a.max_bytes_for_level_base,
                b.max_bytes_for_level_base, &diffs);
  CompareOption("level_compaction_dynamic_level_bytes",
                a.level_compaction_dynamic_level_bytes,
                b.level_compaction_dynamic_level_bytes, &diffs);
  CompareOption("max_bytes_for_level_multiplier",
                a.max_bytes_for_level_multiplier,
                b.max_bytes_for_level_multiplier, &diffs);
  CompareOption("compaction_style", a.compaction_style, b.compaction_style,
                &diffs);
  CompareOption("max_sequential_skip_in_iterations",
                a.max_sequential_skip_in_iterations,
                b.max_sequential_skip_in_iterations, &diffs);
  CompareOption("memtable_prefix_bloom_size_ratio",
                a.memtable_prefix_bloom_size_ratio,
                b.memtable_prefix_bloom_size_ratio, &diffs);
  CompareOption("bloom_locality", a.bloom_locality, b.bloom_locality, &diffs);
  CompareOption("arena_block_size", a.arena_block_size, b.arena_block_size,
                &diffs);
  CompareOption("disable_auto_compactions", a.disable_auto_compactions,
                b.disable_auto_compactions, &diffs);
  CompareOption("soft_pending_compaction_bytes_limit",
                a.soft_pending_compaction_bytes_limit,
                b.soft_pending_compaction_bytes_limit, &diffs);
  CompareOption("hard_pending_compaction_bytes_limit",
                a.hard_pending_compaction_bytes_limit,
                b.hard_pending_compaction_bytes_limit, &diffs);
  CompareOption("report_bg_io_stats", a.report_bg_io_stats,
                b.report_bg_io_stats, &diffs);
  CompareOption("enable_blob_files", a.enable_blob_files, b.enable_blob_files,
                &diffs);
  CompareOption("min_blob_size", a.min_blob_size, b.min_blob_size, &diffs);
  CompareOption("blob_file_size", a.blob_file_size, b.blob_file_size, &diffs);
  CompareOption("blob_compression_type", a.blob_compression_type,
                b.blob_compression_type, &diffs);
  CompareOption("enable_blob_garbage_collection",
                a.enable_blob_garbage_collection,
                b.enable_blob_garbage_collection, &diffs);
  CompareOption("blob_garbage_collection_age_cutoff",
                a.blob_garbage_collection_age_cutoff,
                b.blob_garbage_collection_age_cutoff, &diffs);

  return diffs;
}

// Compare full configurations
std::vector<ConfigDifference> ConfigDiff::Compare(
    const DBOptions& db_options_a,
    const std::vector<ColumnFamilyDescriptor>& cf_descs_a,
    const DBOptions& db_options_b,
    const std::vector<ColumnFamilyDescriptor>& cf_descs_b) {
  std::vector<ConfigDifference> diffs;

  // Compare DB options
  auto db_diffs = CompareDBOptions(db_options_a, db_options_b);
  diffs.insert(diffs.end(), db_diffs.begin(), db_diffs.end());

  // Compare column family count
  if (cf_descs_a.size() != cf_descs_b.size()) {
    ConfigDifference diff;
    diff.option_name = "column_family_count";
    diff.value_a = ToString(cf_descs_a.size());
    diff.value_b = ToString(cf_descs_b.size());
    diff.severity = ConfigDifference::Severity::kWarning;
    diff.explanation = "Different number of column families";
    diff.recommendation =
        "Verify that the column family configuration is intentional";
    diffs.push_back(diff);
  }

  // Compare default column family (usually at index 0)
  if (!cf_descs_a.empty() && !cf_descs_b.empty()) {
    auto cf_diffs = CompareColumnFamilyOptions(cf_descs_a[0].options,
                                               cf_descs_b[0].options);
    // Prefix option names with CF name
    for (auto& diff : cf_diffs) {
      diff.option_name = cf_descs_a[0].name + "." + diff.option_name;
    }
    diffs.insert(diffs.end(), cf_diffs.begin(), cf_diffs.end());
  }

  return diffs;
}

// Generate text report
static std::string GenerateTextReport(
    const std::vector<ConfigDifference>& diffs) {
  std::ostringstream oss;

  oss << "Configuration Differences\n";
  oss << "=========================\n\n";

  // Count by severity
  size_t critical_count = 0;
  size_t warning_count = 0;
  size_t info_count = 0;
  ConfigDiff::CountBySeverity(diffs, &critical_count, &warning_count,
                              &info_count);

  // Report critical differences first
  if (critical_count > 0) {
    oss << "CRITICAL (" << critical_count << "):\n";
    oss << std::string(80, '-') << "\n";
    for (const auto& diff : diffs) {
      if (diff.severity == ConfigDifference::Severity::kCritical) {
        oss << diff.option_name << ": " << diff.value_a << " vs "
            << diff.value_b << "\n";
        oss << "  Impact: " << diff.explanation << "\n";
        oss << "  Recommendation: " << diff.recommendation << "\n\n";
      }
    }
  }

  // Report warnings
  if (warning_count > 0) {
    oss << "WARNING (" << warning_count << "):\n";
    oss << std::string(80, '-') << "\n";
    for (const auto& diff : diffs) {
      if (diff.severity == ConfigDifference::Severity::kWarning) {
        oss << diff.option_name << ": " << diff.value_a << " vs "
            << diff.value_b << "\n";
        oss << "  Impact: " << diff.explanation << "\n";
        oss << "  Recommendation: " << diff.recommendation << "\n\n";
      }
    }
  }

  // Report info
  if (info_count > 0) {
    oss << "INFO (" << info_count << "):\n";
    oss << std::string(80, '-') << "\n";
    for (const auto& diff : diffs) {
      if (diff.severity == ConfigDifference::Severity::kInfo) {
        oss << diff.option_name << ": " << diff.value_a << " vs "
            << diff.value_b << "\n";
        oss << "  Note: " << diff.explanation << "\n\n";
      }
    }
  }

  // Summary
  oss << "Summary:\n";
  oss << "--------\n";
  oss << "  " << critical_count << " CRITICAL difference(s)\n";
  oss << "  " << warning_count << " WARNING(s)\n";
  oss << "  " << info_count << " INFO\n";

  if (diffs.empty()) {
    oss << "\nNo configuration differences found.\n";
  }

  return oss.str();
}

// Generate JSON report
static std::string GenerateJsonReport(
    const std::vector<ConfigDifference>& diffs) {
  std::ostringstream oss;

  oss << "{\n";
  oss << "  \"differences\": [\n";

  for (size_t i = 0; i < diffs.size(); ++i) {
    const auto& diff = diffs[i];
    oss << "    {\n";
    oss << "      \"option\": \"" << JsonEscape(diff.option_name) << "\",\n";
    oss << "      \"value_a\": \"" << JsonEscape(diff.value_a) << "\",\n";
    oss << "      \"value_b\": \"" << JsonEscape(diff.value_b) << "\",\n";
    oss << "      \"severity\": \"" << SeverityToString(diff.severity)
        << "\",\n";
    oss << "      \"explanation\": \"" << JsonEscape(diff.explanation)
        << "\",\n";
    oss << "      \"recommendation\": \"" << JsonEscape(diff.recommendation)
        << "\"\n";
    oss << "    }";
    if (i < diffs.size() - 1) {
      oss << ",";
    }
    oss << "\n";
  }

  oss << "  ],\n";

  // Summary
  size_t critical_count = 0;
  size_t warning_count = 0;
  size_t info_count = 0;
  ConfigDiff::CountBySeverity(diffs, &critical_count, &warning_count,
                              &info_count);

  oss << "  \"summary\": {\n";
  oss << "    \"total\": " << diffs.size() << ",\n";
  oss << "    \"critical\": " << critical_count << ",\n";
  oss << "    \"warning\": " << warning_count << ",\n";
  oss << "    \"info\": " << info_count << "\n";
  oss << "  }\n";
  oss << "}\n";

  return oss.str();
}

// Generate HTML report
static std::string GenerateHtmlReport(
    const std::vector<ConfigDifference>& diffs) {
  std::ostringstream oss;

  oss << "<!DOCTYPE html>\n";
  oss << "<html>\n";
  oss << "<head>\n";
  oss << "  <title>RocksDB Configuration Diff Report</title>\n";
  oss << "  <style>\n";
  oss << "    body { font-family: Arial, sans-serif; margin: 20px; }\n";
  oss << "    h1 { color: #333; }\n";
  oss << "    table { border-collapse: collapse; width: 100%; "
         "margin-bottom: 20px; }\n";
  oss << "    th, td { border: 1px solid #ddd; padding: 12px; "
         "text-align: left; }\n";
  oss << "    th { background-color: #f2f2f2; font-weight: bold; }\n";
  oss << "    .critical { background-color: #ffcccc; }\n";
  oss << "    .warning { background-color: #ffffcc; }\n";
  oss << "    .info { background-color: #ccffcc; }\n";
  oss << "    .summary { background-color: #f9f9f9; padding: 15px; "
         "border-radius: 5px; }\n";
  oss << "  </style>\n";
  oss << "</head>\n";
  oss << "<body>\n";
  oss << "  <h1>RocksDB Configuration Diff Report</h1>\n";

  if (diffs.empty()) {
    oss << "  <p>No configuration differences found.</p>\n";
  } else {
    oss << "  <table>\n";
    oss << "    <thead>\n";
    oss << "      <tr>\n";
    oss << "        <th>Severity</th>\n";
    oss << "        <th>Option</th>\n";
    oss << "        <th>Value A</th>\n";
    oss << "        <th>Value B</th>\n";
    oss << "        <th>Explanation</th>\n";
    oss << "        <th>Recommendation</th>\n";
    oss << "      </tr>\n";
    oss << "    </thead>\n";
    oss << "    <tbody>\n";

    for (const auto& diff : diffs) {
      std::string severity_class;
      switch (diff.severity) {
        case ConfigDifference::Severity::kCritical:
          severity_class = "critical";
          break;
        case ConfigDifference::Severity::kWarning:
          severity_class = "warning";
          break;
        case ConfigDifference::Severity::kInfo:
          severity_class = "info";
          break;
      }

      oss << "      <tr class=\"" << severity_class << "\">\n";
      oss << "        <td>" << SeverityToString(diff.severity) << "</td>\n";
      oss << "        <td>" << HtmlEscape(diff.option_name) << "</td>\n";
      oss << "        <td>" << HtmlEscape(diff.value_a) << "</td>\n";
      oss << "        <td>" << HtmlEscape(diff.value_b) << "</td>\n";
      oss << "        <td>" << HtmlEscape(diff.explanation) << "</td>\n";
      oss << "        <td>" << HtmlEscape(diff.recommendation) << "</td>\n";
      oss << "      </tr>\n";
    }

    oss << "    </tbody>\n";
    oss << "  </table>\n";
  }

  // Summary
  size_t critical_count = 0;
  size_t warning_count = 0;
  size_t info_count = 0;
  ConfigDiff::CountBySeverity(diffs, &critical_count, &warning_count,
                              &info_count);

  oss << "  <div class=\"summary\">\n";
  oss << "    <h2>Summary</h2>\n";
  oss << "    <ul>\n";
  oss << "      <li>Total differences: " << diffs.size() << "</li>\n";
  oss << "      <li>Critical: " << critical_count << "</li>\n";
  oss << "      <li>Warning: " << warning_count << "</li>\n";
  oss << "      <li>Info: " << info_count << "</li>\n";
  oss << "    </ul>\n";
  oss << "  </div>\n";
  oss << "</body>\n";
  oss << "</html>\n";

  return oss.str();
}

// Generate report
std::string ConfigDiff::GenerateReport(
    const std::vector<ConfigDifference>& diffs, ReportFormat format) {
  switch (format) {
    case ReportFormat::kText:
      return GenerateTextReport(diffs);
    case ReportFormat::kJSON:
      return GenerateJsonReport(diffs);
    case ReportFormat::kHTML:
      return GenerateHtmlReport(diffs);
    default:
      return "Unknown report format";
  }
}

// Count by severity
void ConfigDiff::CountBySeverity(const std::vector<ConfigDifference>& diffs,
                                 size_t* critical_count, size_t* warning_count,
                                 size_t* info_count) {
  *critical_count = 0;
  *warning_count = 0;
  *info_count = 0;

  for (const auto& diff : diffs) {
    switch (diff.severity) {
      case ConfigDifference::Severity::kCritical:
        ++(*critical_count);
        break;
      case ConfigDifference::Severity::kWarning:
        ++(*warning_count);
        break;
      case ConfigDifference::Severity::kInfo:
        ++(*info_count);
        break;
    }
  }
}

// Filter by severity
std::vector<ConfigDifference> ConfigDiff::FilterBySeverity(
    const std::vector<ConfigDifference>& diffs,
    ConfigDifference::Severity min_severity) {
  std::vector<ConfigDifference> filtered;

  for (const auto& diff : diffs) {
    if (diff.severity >= min_severity) {
      filtered.push_back(diff);
    }
  }

  return filtered;
}

}  // namespace ROCKSDB_NAMESPACE
