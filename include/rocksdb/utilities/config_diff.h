// Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).

// This file contains utility functions for comparing RocksDB configurations
// to detect drift and misconfigurations across environments.

#pragma once

#include <string>
#include <vector>

#include "rocksdb/db.h"
#include "rocksdb/options.h"
#include "rocksdb/status.h"

namespace ROCKSDB_NAMESPACE {

struct ConfigOptions;

// Represents a single configuration difference between two RocksDB instances
struct ConfigDifference {
  // The name of the option that differs
  std::string option_name;

  // The value in configuration A
  std::string value_a;

  // The value in configuration B
  std::string value_b;

  // Severity level of the difference
  enum class Severity {
    kInfo,      // Cosmetic difference, no significant impact
    kWarning,   // Potential performance impact
    kCritical   // Likely to cause issues or write stalls
  };
  Severity severity;

  // Human-readable explanation of the impact of this difference
  std::string explanation;

  // Recommended action to address this difference
  std::string recommendation;

  ConfigDifference()
      : severity(Severity::kInfo) {}

  ConfigDifference(const std::string& name, const std::string& val_a,
                   const std::string& val_b, Severity sev = Severity::kInfo)
      : option_name(name),
        value_a(val_a),
        value_b(val_b),
        severity(sev) {}
};

// Report format for the diff output
enum class ReportFormat {
  kText,  // Human-readable text format
  kJSON,  // JSON format for programmatic processing
  kHTML   // HTML format for web display
};

// Utility class for comparing RocksDB configurations
class ConfigDiff {
 public:
  // Load configuration from an OPTIONS file
  // @param config_options Controls the loading behavior (e.g., ignore unknown
  // options)
  // @param options_file_path Path to the OPTIONS file
  // @param db_options Output DBOptions
  // @param cf_descs Output ColumnFamilyDescriptors
  // @return Status::OK on success
  static Status LoadConfig(const ConfigOptions& config_options,
                           const std::string& options_file_path,
                           DBOptions* db_options,
                           std::vector<ColumnFamilyDescriptor>* cf_descs);

  // Overload that uses default ConfigOptions
  static Status LoadConfig(const std::string& options_file_path,
                           DBOptions* db_options,
                           std::vector<ColumnFamilyDescriptor>* cf_descs);

  // Compare two DBOptions configurations
  // @param options_a First configuration
  // @param options_b Second configuration
  // @return Vector of differences found
  static std::vector<ConfigDifference> CompareDBOptions(
      const DBOptions& options_a, const DBOptions& options_b);

  // Compare two ColumnFamilyOptions configurations
  // @param options_a First configuration
  // @param options_b Second configuration
  // @return Vector of differences found
  static std::vector<ConfigDifference> CompareColumnFamilyOptions(
      const ColumnFamilyOptions& options_a,
      const ColumnFamilyOptions& options_b);

  // Compare full configurations including DB options and column families
  // @param db_options_a First DB options
  // @param cf_descs_a First column family descriptors
  // @param db_options_b Second DB options
  // @param cf_descs_b Second column family descriptors
  // @return Vector of differences found
  static std::vector<ConfigDifference> Compare(
      const DBOptions& db_options_a,
      const std::vector<ColumnFamilyDescriptor>& cf_descs_a,
      const DBOptions& db_options_b,
      const std::vector<ColumnFamilyDescriptor>& cf_descs_b);

  // Generate a report from the differences
  // @param diffs Vector of differences to report
  // @param format Report format (text, JSON, or HTML)
  // @return Formatted report string
  static std::string GenerateReport(
      const std::vector<ConfigDifference>& diffs,
      ReportFormat format = ReportFormat::kText);

  // Count differences by severity
  static void CountBySeverity(const std::vector<ConfigDifference>& diffs,
                              size_t* critical_count, size_t* warning_count,
                              size_t* info_count);

  // Filter differences by minimum severity
  static std::vector<ConfigDifference> FilterBySeverity(
      const std::vector<ConfigDifference>& diffs,
      ConfigDifference::Severity min_severity);
};

}  // namespace ROCKSDB_NAMESPACE
