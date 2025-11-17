// Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).

#pragma once

#include <functional>
#include <string>
#include <vector>

#include "rocksdb/status.h"

namespace ROCKSDB_NAMESPACE {

struct Options;
struct DBOptions;
struct ColumnFamilyOptions;

// Validation levels control which checks are performed during configuration
// validation. Levels can be combined using bitwise OR.
enum class ValidationLevel {
  // Type/range checks only (fastest, <1ms)
  kSyntax = 0x01,

  // Cross-option dependencies and memory budget calculations (<10ms)
  kSemantic = 0x02,

  // Suboptimal settings warnings (non-fatal, <50ms)
  kPerformance = 0x04,

  // Memory/disk/CPU resource checks (<100ms)
  kSystemResource = 0x08,

  // Fast validation: syntax + semantic checks
  kBasic = kSyntax | kSemantic,

  // Complete validation: all checks
  kFull = kSyntax | kSemantic | kPerformance | kSystemResource
};

// Enable bitwise OR operations for ValidationLevel
inline ValidationLevel operator|(ValidationLevel a, ValidationLevel b) {
  return static_cast<ValidationLevel>(static_cast<int>(a) | static_cast<int>(b));
}

inline ValidationLevel operator&(ValidationLevel a, ValidationLevel b) {
  return static_cast<ValidationLevel>(static_cast<int>(a) & static_cast<int>(b));
}

inline bool HasValidationLevel(ValidationLevel level, ValidationLevel check) {
  return (static_cast<int>(level) & static_cast<int>(check)) != 0;
}

// Result of configuration validation containing errors, warnings, and
// optimization suggestions
struct ValidationResult {
  // OK if configuration is valid, InvalidArgument with detailed message if not
  Status status;

  // Non-fatal issues that may affect performance but don't prevent DB opening
  std::vector<std::string> warnings;

  // Optimization hints and suggestions for better configuration
  std::vector<std::string> suggestions;

  ValidationResult() : status(Status::OK()) {}
  explicit ValidationResult(const Status& s) : status(s) {}

  // Check if validation passed (no errors, may have warnings)
  bool IsValid() const { return status.ok(); }

  // Check if there are any warnings or suggestions
  bool HasWarnings() const { return !warnings.empty(); }
  bool HasSuggestions() const { return !suggestions.empty(); }
};

// Configuration validator that checks RocksDB options for invalid,
// dangerous, or suboptimal settings before DB open.
//
// Usage:
//   Options options;
//   // ... configure options ...
//
//   auto result = ConfigValidator::Validate(options);
//   if (!result.IsValid()) {
//     std::cerr << "Invalid config: " << result.status.ToString() << "\n";
//     return 1;
//   }
//
//   for (const auto& warning : result.warnings) {
//     std::cerr << "WARNING: " << warning << "\n";
//   }
class ConfigValidator {
 public:
  // Validate options with specified validation level (standalone, before DB::Open)
  //
  // This performs configuration validation without requiring a DB path.
  // System resource validation (disk space checks) will be skipped.
  //
  // @param options The options to validate
  // @param level Which validation levels to perform (default: full validation)
  // @return ValidationResult with status, warnings, and suggestions
  static ValidationResult Validate(
      const Options& options,
      ValidationLevel level = ValidationLevel::kFull);

  // Validate options with DB path (enables disk space and system resource checks)
  //
  // @param options The options to validate
  // @param dbpath Database path for disk space validation
  // @param level Which validation levels to perform (default: full validation)
  // @return ValidationResult with status, warnings, and suggestions
  static ValidationResult Validate(
      const Options& options,
      const std::string& dbpath,
      ValidationLevel level = ValidationLevel::kFull);

  // Validate DBOptions and ColumnFamilyOptions separately
  //
  // @param db_options The DB options to validate
  // @param cf_options The column family options to validate
  // @param level Which validation levels to perform
  // @return ValidationResult with status, warnings, and suggestions
  static ValidationResult Validate(
      const DBOptions& db_options,
      const ColumnFamilyOptions& cf_options,
      ValidationLevel level = ValidationLevel::kFull);

  // Validate DBOptions and ColumnFamilyOptions with DB path
  //
  // @param db_options The DB options to validate
  // @param cf_options The column family options to validate
  // @param dbpath Database path for disk space validation
  // @param level Which validation levels to perform
  // @return ValidationResult with status, warnings, and suggestions
  static ValidationResult Validate(
      const DBOptions& db_options,
      const ColumnFamilyOptions& cf_options,
      const std::string& dbpath,
      ValidationLevel level = ValidationLevel::kFull);

  // Register a custom validation function
  //
  // Custom validators are called after built-in validators. They can add
  // additional application-specific validation logic.
  //
  // @param name Unique name for this validator
  // @param validator Function that takes Options and returns Status
  static void RegisterValidator(
      const std::string& name,
      std::function<Status(const Options&)> validator);

  // Remove a previously registered custom validator
  //
  // @param name Name of the validator to remove
  static void UnregisterValidator(const std::string& name);

  // Clear all custom validators
  static void ClearCustomValidators();
};

}  // namespace ROCKSDB_NAMESPACE
