//  Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).

#include "rocksdb/config_validator.h"

#include <memory>

#include "port/stack_trace.h"
#include "rocksdb/cache.h"
#include "rocksdb/options.h"
#include "rocksdb/table.h"
#include "table/block_based/block_based_table_factory.h"
#include "test_util/testharness.h"
#include "test_util/testutil.h"

namespace ROCKSDB_NAMESPACE {

class ConfigValidatorTest : public testing::Test {
 public:
  ConfigValidatorTest() {}
};

// Test syntax validation - write buffer size

TEST_F(ConfigValidatorTest, ValidateWriteBufferSizeZero) {
  Options options;
  options.write_buffer_size = 0;

  auto result =
      ConfigValidator::Validate(options, ValidationLevel::kSyntax);
  ASSERT_FALSE(result.status.ok());
  ASSERT_TRUE(result.status.IsInvalidArgument());
  ASSERT_TRUE(result.status.ToString().find("write_buffer_size") !=
              std::string::npos);
}

TEST_F(ConfigValidatorTest, ValidateWriteBufferSizeValid) {
  Options options;
  options.write_buffer_size = 64 * 1024 * 1024;  // 64MB

  auto result =
      ConfigValidator::Validate(options, ValidationLevel::kSyntax);
  ASSERT_TRUE(result.status.ok());
}

// Test syntax validation - max write buffer number

TEST_F(ConfigValidatorTest, ValidateMaxWriteBufferNumberZero) {
  Options options;
  options.max_write_buffer_number = 0;

  auto result =
      ConfigValidator::Validate(options, ValidationLevel::kSyntax);
  ASSERT_FALSE(result.status.ok());
  ASSERT_TRUE(result.status.IsInvalidArgument());
  ASSERT_TRUE(result.status.ToString().find("max_write_buffer_number") !=
              std::string::npos);
}

// Test syntax validation - compaction triggers

TEST_F(ConfigValidatorTest, ValidateLevel0StopWritesTriggerInvalid) {
  Options options;
  options.level0_file_num_compaction_trigger = 10;
  options.level0_stop_writes_trigger = 5;  // Invalid: < compaction trigger

  auto result =
      ConfigValidator::Validate(options, ValidationLevel::kSyntax);
  ASSERT_FALSE(result.status.ok());
  ASSERT_TRUE(result.status.IsInvalidArgument());
  ASSERT_TRUE(result.status.ToString().find("level0_stop_writes_trigger") !=
              std::string::npos);
}

TEST_F(ConfigValidatorTest, ValidateLevel0SlowdownWritesTriggerInvalid) {
  Options options;
  options.level0_file_num_compaction_trigger = 10;
  options.level0_slowdown_writes_trigger = 8;
  options.level0_stop_writes_trigger = 5;  // Invalid: < slowdown trigger

  auto result =
      ConfigValidator::Validate(options, ValidationLevel::kSyntax);
  ASSERT_FALSE(result.status.ok());
  ASSERT_TRUE(result.status.IsInvalidArgument());
}

TEST_F(ConfigValidatorTest, ValidateLevel0TriggersValid) {
  Options options;
  options.level0_file_num_compaction_trigger = 4;
  options.level0_slowdown_writes_trigger = 20;
  options.level0_stop_writes_trigger = 36;

  auto result =
      ConfigValidator::Validate(options, ValidationLevel::kSyntax);
  ASSERT_TRUE(result.status.ok());
}

// Test syntax validation - level compaction configuration

TEST_F(ConfigValidatorTest, ValidateLevelCompactionMaxBytesZero) {
  Options options;
  options.compaction_style = kCompactionStyleLevel;
  options.max_bytes_for_level_base = 0;  // Invalid for level compaction

  auto result =
      ConfigValidator::Validate(options, ValidationLevel::kSyntax);
  ASSERT_FALSE(result.status.ok());
  ASSERT_TRUE(result.status.IsInvalidArgument());
  ASSERT_TRUE(result.status.ToString().find("max_bytes_for_level_base") !=
              std::string::npos);
}

TEST_F(ConfigValidatorTest, ValidateLevelCompactionTargetFileSizeZero) {
  Options options;
  options.compaction_style = kCompactionStyleLevel;
  options.target_file_size_base = 0;  // Invalid

  auto result =
      ConfigValidator::Validate(options, ValidationLevel::kSyntax);
  ASSERT_FALSE(result.status.ok());
  ASSERT_TRUE(result.status.IsInvalidArgument());
  ASSERT_TRUE(result.status.ToString().find("target_file_size_base") !=
              std::string::npos);
}

TEST_F(ConfigValidatorTest, ValidateLevelCompactionMultiplierInvalid) {
  Options options;
  options.compaction_style = kCompactionStyleLevel;
  options.max_bytes_for_level_multiplier = 1;  // Invalid: must be > 1

  auto result =
      ConfigValidator::Validate(options, ValidationLevel::kSyntax);
  ASSERT_FALSE(result.status.ok());
  ASSERT_TRUE(result.status.IsInvalidArgument());
  ASSERT_TRUE(result.status.ToString().find("max_bytes_for_level_multiplier") !=
              std::string::npos);
}

// Test semantic validation - memory budget

TEST_F(ConfigValidatorTest, ValidateMemoryBudgetExceeded) {
  Options options;
  options.write_buffer_size = 512 * 1024 * 1024;        // 512MB
  options.max_write_buffer_number = 10;                 // 5GB total
  options.db_write_buffer_size = 1 * 1024 * 1024 * 1024;  // 1GB - too small!

  auto result =
      ConfigValidator::Validate(options, ValidationLevel::kSemantic);
  ASSERT_FALSE(result.status.ok());
  ASSERT_TRUE(result.status.IsInvalidArgument());
  ASSERT_TRUE(result.status.ToString().find("Memtable budget") !=
              std::string::npos);
}

TEST_F(ConfigValidatorTest, ValidateMemoryBudgetValid) {
  Options options;
  options.write_buffer_size = 64 * 1024 * 1024;  // 64MB
  options.max_write_buffer_number = 3;            // 192MB total
  options.db_write_buffer_size = 512 * 1024 * 1024;  // 512MB - plenty

  auto result =
      ConfigValidator::Validate(options, ValidationLevel::kSemantic);
  ASSERT_TRUE(result.status.ok());
}

// Test semantic validation - min_write_buffer_number_to_merge

TEST_F(ConfigValidatorTest, ValidateMinWriteBufferNumberToMergeInvalid) {
  Options options;
  options.max_write_buffer_number = 3;
  options.min_write_buffer_number_to_merge = 5;  // Invalid: > max

  auto result =
      ConfigValidator::Validate(options, ValidationLevel::kSyntax);
  ASSERT_FALSE(result.status.ok());
  ASSERT_TRUE(result.status.IsInvalidArgument());
  ASSERT_TRUE(result.status.ToString().find("min_write_buffer_number_to_merge") !=
              std::string::npos);
}

// Test performance validation - small block cache

TEST_F(ConfigValidatorTest, PerformanceWarningSmallBlockCache) {
  BlockBasedTableOptions table_options;
  table_options.block_cache = NewLRUCache(32 * 1024 * 1024);  // 32MB - small

  Options options;
  options.table_factory.reset(NewBlockBasedTableFactory(table_options));

  auto result =
      ConfigValidator::Validate(options, ValidationLevel::kPerformance);
  ASSERT_TRUE(result.status.ok());  // Not an error, just a warning
  ASSERT_TRUE(result.HasWarnings());
  ASSERT_TRUE(result.warnings[0].find("block_cache_size") != std::string::npos);
}

TEST_F(ConfigValidatorTest, PerformanceNoWarningLargeBlockCache) {
  BlockBasedTableOptions table_options;
  table_options.block_cache = NewLRUCache(512 * 1024 * 1024);  // 512MB - good

  Options options;
  options.table_factory.reset(NewBlockBasedTableFactory(table_options));

  auto result =
      ConfigValidator::Validate(options, ValidationLevel::kPerformance);
  ASSERT_TRUE(result.status.ok());
  // May still have other warnings, but not about block cache size
}

// Test performance validation - no bloom filter

TEST_F(ConfigValidatorTest, PerformanceWarningNoBloomFilter) {
  BlockBasedTableOptions table_options;
  table_options.block_cache = NewLRUCache(512 * 1024 * 1024);
  table_options.filter_policy.reset();  // No bloom filter

  Options options;
  options.table_factory.reset(NewBlockBasedTableFactory(table_options));

  auto result =
      ConfigValidator::Validate(options, ValidationLevel::kPerformance);
  ASSERT_TRUE(result.status.ok());
  ASSERT_TRUE(result.HasWarnings());
  bool found_bloom_warning = false;
  for (const auto& warning : result.warnings) {
    if (warning.find("bloom filter") != std::string::npos) {
      found_bloom_warning = true;
      break;
    }
  }
  ASSERT_TRUE(found_bloom_warning);
}

// Test performance validation - inefficient level multiplier

TEST_F(ConfigValidatorTest, PerformanceWarningIneffLevelMultiplier) {
  Options options;
  options.compaction_style = kCompactionStyleLevel;
  options.max_bytes_for_level_multiplier = 3;  // Too low

  auto result =
      ConfigValidator::Validate(options, ValidationLevel::kPerformance);
  ASSERT_TRUE(result.status.ok());
  ASSERT_TRUE(result.HasWarnings());
  bool found_multiplier_warning = false;
  for (const auto& warning : result.warnings) {
    if (warning.find("max_bytes_for_level_multiplier") != std::string::npos) {
      found_multiplier_warning = true;
      break;
    }
  }
  ASSERT_TRUE(found_multiplier_warning);
}

// Test performance validation - no compression

TEST_F(ConfigValidatorTest, PerformanceWarningNoCompression) {
  Options options;
  options.compression = kNoCompression;
  options.bottommost_compression = kNoCompression;

  auto result =
      ConfigValidator::Validate(options, ValidationLevel::kPerformance);
  ASSERT_TRUE(result.status.ok());
  ASSERT_TRUE(result.HasWarnings());
  bool found_compression_warning = false;
  for (const auto& warning : result.warnings) {
    if (warning.find("Compression") != std::string::npos) {
      found_compression_warning = true;
      break;
    }
  }
  ASSERT_TRUE(found_compression_warning);
}

// Test validation levels

TEST_F(ConfigValidatorTest, ValidationLevelBasic) {
  Options options;
  options.write_buffer_size = 0;  // Syntax error

  // Basic validation should catch syntax errors
  auto result = ConfigValidator::Validate(options, ValidationLevel::kBasic);
  ASSERT_FALSE(result.status.ok());
}

TEST_F(ConfigValidatorTest, ValidationLevelSyntaxOnly) {
  Options options;
  options.compression = kNoCompression;  // Would trigger performance warning

  // Syntax-only validation should not produce performance warnings
  auto result = ConfigValidator::Validate(options, ValidationLevel::kSyntax);
  ASSERT_TRUE(result.status.ok());
  ASSERT_FALSE(result.HasWarnings());  // No warnings from performance checks
}

TEST_F(ConfigValidatorTest, ValidationLevelFull) {
  BlockBasedTableOptions table_options;
  table_options.block_cache = NewLRUCache(32 * 1024 * 1024);  // Small cache

  Options options;
  options.table_factory.reset(NewBlockBasedTableFactory(table_options));
  options.compression = kNoCompression;

  // Full validation should produce warnings
  auto result = ConfigValidator::Validate(options, ValidationLevel::kFull);
  ASSERT_TRUE(result.status.ok());
  ASSERT_TRUE(result.HasWarnings());
}

// Test custom validators

TEST_F(ConfigValidatorTest, CustomValidatorSuccess) {
  ConfigValidator::RegisterValidator(
      "test_validator", [](const Options& options) -> Status {
        if (options.write_buffer_size < 128 * 1024 * 1024) {
          return Status::InvalidArgument("Custom: write_buffer_size too small");
        }
        return Status::OK();
      });

  Options options;
  options.write_buffer_size = 256 * 1024 * 1024;  // Passes custom check

  auto result = ConfigValidator::Validate(options);
  ASSERT_TRUE(result.status.ok());

  ConfigValidator::ClearCustomValidators();
}

TEST_F(ConfigValidatorTest, CustomValidatorFailure) {
  ConfigValidator::RegisterValidator(
      "test_validator", [](const Options& options) -> Status {
        if (options.write_buffer_size < 128 * 1024 * 1024) {
          return Status::InvalidArgument("Custom: write_buffer_size too small");
        }
        return Status::OK();
      });

  Options options;
  options.write_buffer_size = 64 * 1024 * 1024;  // Fails custom check

  auto result = ConfigValidator::Validate(options);
  ASSERT_FALSE(result.status.ok());
  ASSERT_TRUE(result.status.ToString().find("Custom") != std::string::npos);

  ConfigValidator::ClearCustomValidators();
}

// Test background jobs validation

TEST_F(ConfigValidatorTest, ValidateBackgroundJobsNegativeInvalid) {
  Options options;
  options.max_background_jobs = -2;  // Invalid: only -1, 0, or positive

  auto result =
      ConfigValidator::Validate(options, ValidationLevel::kSyntax);
  ASSERT_FALSE(result.status.ok());
  ASSERT_TRUE(result.status.IsInvalidArgument());
}

TEST_F(ConfigValidatorTest, ValidateBackgroundJobsValid) {
  Options options;
  options.max_background_jobs = 4;

  auto result =
      ConfigValidator::Validate(options, ValidationLevel::kSyntax);
  ASSERT_TRUE(result.status.ok());
}

// Test validation result structure

TEST_F(ConfigValidatorTest, ValidationResultStructure) {
  ValidationResult result;
  ASSERT_TRUE(result.IsValid());
  ASSERT_FALSE(result.HasWarnings());
  ASSERT_FALSE(result.HasSuggestions());

  result.warnings.push_back("test warning");
  ASSERT_TRUE(result.HasWarnings());

  result.suggestions.push_back("test suggestion");
  ASSERT_TRUE(result.HasSuggestions());

  result.status = Status::InvalidArgument("test error");
  ASSERT_FALSE(result.IsValid());
}

}  // namespace ROCKSDB_NAMESPACE

int main(int argc, char** argv) {
  ROCKSDB_NAMESPACE::port::InstallStackTraceHandler();
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
