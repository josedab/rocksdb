//  Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).

#pragma once

#include <functional>
#include <string>
#include <vector>

#include "rocksdb/options.h"
#include "rocksdb/status.h"

namespace ROCKSDB_NAMESPACE {

// Validation levels for configuration validation
enum class ValidationLevel {
  kSyntax = 0x01,        // Type/range checks only
  kSemantic = 0x02,      // Cross-option dependencies
  kPerformance = 0x04,   // Suboptimal settings (warnings)
  kSystemResource = 0x08,  // Memory/disk/CPU checks

  kBasic = kSyntax | kSemantic,  // Fast validation
  kFull = kSyntax | kSemantic | kPerformance | kSystemResource  // Complete
};

// Allow bitwise operations on ValidationLevel
inline ValidationLevel operator|(ValidationLevel lhs, ValidationLevel rhs) {
  return static_cast<ValidationLevel>(static_cast<int>(lhs) |
                                      static_cast<int>(rhs));
}

inline ValidationLevel operator&(ValidationLevel lhs, ValidationLevel rhs) {
  return static_cast<ValidationLevel>(static_cast<int>(lhs) &
                                      static_cast<int>(rhs));
}

inline bool HasLevel(ValidationLevel level, ValidationLevel check) {
  return static_cast<int>(level & check) != 0;
}

// Result of configuration validation
struct ValidationResult {
  Status status;  // OK or InvalidArgument for errors
  std::vector<std::string> warnings;      // Non-fatal issues
  std::vector<std::string> suggestions;   // Optimization hints

  ValidationResult() : status(Status::OK()) {}
  explicit ValidationResult(const Status& s) : status(s) {}

  // Check if validation passed (no errors)
  bool IsValid() const { return status.ok(); }

  // Check if there are any warnings
  bool HasWarnings() const { return !warnings.empty(); }

  // Check if there are any suggestions
  bool HasSuggestions() const { return !suggestions.empty(); }
};

// Configuration validator for RocksDB options
class ConfigValidator {
 public:
  // Validate options (standalone, before DB::Open)
  static ValidationResult Validate(
      const Options& options,
      ValidationLevel level = ValidationLevel::kFull);

  // Validate DBOptions and ColumnFamilyOptions separately
  static ValidationResult Validate(
      const DBOptions& db_options,
      const ColumnFamilyOptions& cf_options,
      ValidationLevel level = ValidationLevel::kFull);

  // Validate with DB path (for disk space checks)
  static ValidationResult Validate(
      const Options& options, const std::string& dbpath,
      ValidationLevel level = ValidationLevel::kFull);

  // Validate DBOptions and ColumnFamilyOptions with DB path
  static ValidationResult Validate(
      const DBOptions& db_options, const ColumnFamilyOptions& cf_options,
      const std::string& dbpath, ValidationLevel level = ValidationLevel::kFull);

  // Register custom validators (plugin support)
  // The validator function should return Status::OK() if valid,
  // or Status::InvalidArgument() with error message if invalid
  static void RegisterValidator(
      const std::string& name,
      std::function<Status(const Options&)> validator);

  // Clear all registered custom validators
  static void ClearCustomValidators();

 private:
  // Internal validation methods
  static ValidationResult ValidateSyntax(const DBOptions& db_options,
                                          const ColumnFamilyOptions& cf_options);

  static ValidationResult ValidateSemantics(
      const DBOptions& db_options, const ColumnFamilyOptions& cf_options);

  static void AddPerformanceWarnings(const DBOptions& db_options,
                                      const ColumnFamilyOptions& cf_options,
                                      ValidationResult& result);

  static ValidationResult ValidateSystemResources(
      const DBOptions& db_options, const ColumnFamilyOptions& cf_options,
      const std::string& dbpath);

  // Helper methods for specific validations
  static Status ValidateWriteBufferConfig(
      const DBOptions& db_options, const ColumnFamilyOptions& cf_options);

  static Status ValidateCompactionTriggers(
      const ColumnFamilyOptions& cf_options);

  static Status ValidateCompressionSupport(
      const ColumnFamilyOptions& cf_options);

  static Status ValidateLevelCompactionConfig(
      const ColumnFamilyOptions& cf_options);

  static Status ValidateMemoryBudget(const DBOptions& db_options,
                                      const ColumnFamilyOptions& cf_options);

  static Status ValidateBackgroundJobs(const DBOptions& db_options);

  // Check if a compression type is supported in the current build
  static bool IsCompressionSupported(CompressionType type);

  // Get system information
  static size_t GetSystemMemory();
  static int GetCPUCores();
  static size_t GetAvailableDiskSpace(const std::string& path);

  // Custom validators registry
  static std::vector<std::pair<std::string,
                                 std::function<Status(const Options&)>>>&
  GetCustomValidators();
};

}  // namespace ROCKSDB_NAMESPACE
