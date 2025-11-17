// Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).

#include "rocksdb/config_validator.h"

#include "port/port.h"
#include "rocksdb/cache.h"
#include "rocksdb/options.h"
#include "rocksdb/table.h"
#include "table/block_based/block_based_table_factory.h"
#include "test_util/testharness.h"
#include "test_util/testutil.h"

namespace ROCKSDB_NAMESPACE {

class ConfigValidatorTest : public testing::Test {
 public:
  ConfigValidatorTest() : test_dir_(test::PerThreadDBPath("config_validator_test")) {}

  void SetUp() override {
    ASSERT_OK(Env::Default()->CreateDirIfMissing(test_dir_));
  }

  void TearDown() override {
    EXPECT_OK(DestroyDir(Env::Default(), test_dir_));
  }

  Options GetValidOptions() {
    Options options;
    options.create_if_missing = true;
    options.write_buffer_size = 64 * 1024 * 1024;  // 64MB
    options.max_write_buffer_number = 3;
    options.target_file_size_base = 64 * 1024 * 1024;
    options.max_bytes_for_level_base = 256 * 1024 * 1024;
    options.max_bytes_for_level_multiplier = 10;
    options.level0_file_num_compaction_trigger = 4;
    options.level0_slowdown_writes_trigger = 20;
    options.level0_stop_writes_trigger = 36;
    options.max_background_jobs = 4;

    BlockBasedTableOptions table_options;
    table_options.block_cache = NewLRUCache(512 * 1024 * 1024);  // 512MB
    table_options.filter_policy.reset(NewBloomFilterPolicy(10));
    options.table_factory.reset(NewBlockBasedTableFactory(table_options));

    return options;
  }

  std::string test_dir_;
};

// Test 1: Valid configuration should pass
TEST_F(ConfigValidatorTest, ValidConfiguration) {
  Options options = GetValidOptions();

  auto result = ConfigValidator::Validate(options, ValidationLevel::kFull);
  ASSERT_TRUE(result.IsValid());
  ASSERT_OK(result.status);
}

// Test 2: Zero write_buffer_size should fail
TEST_F(ConfigValidatorTest, ZeroWriteBufferSize) {
  Options options = GetValidOptions();
  options.write_buffer_size = 0;

  auto result = ConfigValidator::Validate(options, ValidationLevel::kSyntax);
  ASSERT_FALSE(result.IsValid());
  ASSERT_TRUE(result.status.IsInvalidArgument());
  ASSERT_TRUE(result.status.ToString().find("write_buffer_size") !=
              std::string::npos);
}

// Test 3: Zero max_write_buffer_number should fail
TEST_F(ConfigValidatorTest, ZeroMaxWriteBufferNumber) {
  Options options = GetValidOptions();
  options.max_write_buffer_number = 0;

  auto result = ConfigValidator::Validate(options, ValidationLevel::kSyntax);
  ASSERT_FALSE(result.IsValid());
  ASSERT_TRUE(result.status.IsInvalidArgument());
}

// Test 4: Invalid level0 triggers should fail
TEST_F(ConfigValidatorTest, InvalidLevel0Triggers) {
  Options options = GetValidOptions();
  options.level0_stop_writes_trigger = 5;
  options.level0_file_num_compaction_trigger = 10;

  auto result = ConfigValidator::Validate(options, ValidationLevel::kSyntax);
  ASSERT_FALSE(result.IsValid());
  ASSERT_TRUE(result.status.IsInvalidArgument());
  ASSERT_TRUE(result.status.ToString().find("level0_stop_writes_trigger") !=
              std::string::npos);
}

// Test 5: level0_slowdown should be less than level0_stop
TEST_F(ConfigValidatorTest, InvalidLevel0SlowdownTrigger) {
  Options options = GetValidOptions();
  options.level0_slowdown_writes_trigger = 40;
  options.level0_stop_writes_trigger = 36;

  auto result = ConfigValidator::Validate(options, ValidationLevel::kSyntax);
  ASSERT_FALSE(result.IsValid());
  ASSERT_TRUE(result.status.IsInvalidArgument());
}

// Test 6: Level compaction with zero target_file_size_base should fail
TEST_F(ConfigValidatorTest, ZeroTargetFileSizeBase) {
  Options options = GetValidOptions();
  options.compaction_style = kCompactionStyleLevel;
  options.target_file_size_base = 0;

  auto result = ConfigValidator::Validate(options, ValidationLevel::kSyntax);
  ASSERT_FALSE(result.IsValid());
  ASSERT_TRUE(result.status.IsInvalidArgument());
}

// Test 7: Level compaction with zero max_bytes_for_level_base should fail
TEST_F(ConfigValidatorTest, ZeroMaxBytesForLevelBase) {
  Options options = GetValidOptions();
  options.compaction_style = kCompactionStyleLevel;
  options.max_bytes_for_level_base = 0;

  auto result = ConfigValidator::Validate(options, ValidationLevel::kSyntax);
  ASSERT_FALSE(result.IsValid());
  ASSERT_TRUE(result.status.IsInvalidArgument());
}

// Test 8: Level multiplier <= 1 should fail
TEST_F(ConfigValidatorTest, InvalidLevelMultiplier) {
  Options options = GetValidOptions();
  options.compaction_style = kCompactionStyleLevel;
  options.max_bytes_for_level_multiplier = 1;

  auto result = ConfigValidator::Validate(options, ValidationLevel::kSyntax);
  ASSERT_FALSE(result.IsValid());
  ASSERT_TRUE(result.status.IsInvalidArgument());
}

// Test 9: Memtable budget exceeding db_write_buffer_size should fail
TEST_F(ConfigValidatorTest, MemtableBudgetExceedsGlobal) {
  Options options = GetValidOptions();
  options.write_buffer_size = 512 * 1024 * 1024;  // 512MB
  options.max_write_buffer_number = 10;           // Total: 5GB
  options.db_write_buffer_size = 1 * 1024 * 1024 * 1024ULL;  // 1GB

  auto result = ConfigValidator::Validate(options, ValidationLevel::kSemantic);
  ASSERT_FALSE(result.IsValid());
  ASSERT_TRUE(result.status.IsInvalidArgument());
  ASSERT_TRUE(result.status.ToString().find("Memtable budget") !=
              std::string::npos);
}

// Test 10: Small block cache should generate warning
TEST_F(ConfigValidatorTest, SmallBlockCacheWarning) {
  Options options = GetValidOptions();

  BlockBasedTableOptions table_options;
  table_options.block_cache = NewLRUCache(64 * 1024 * 1024);  // 64MB
  options.table_factory.reset(NewBlockBasedTableFactory(table_options));

  auto result =
      ConfigValidator::Validate(options, ValidationLevel::kPerformance);
  ASSERT_TRUE(result.IsValid());
  ASSERT_TRUE(result.HasWarnings());

  bool found_cache_warning = false;
  for (const auto& warning : result.warnings) {
    if (warning.find("block_cache_size") != std::string::npos) {
      found_cache_warning = true;
      break;
    }
  }
  ASSERT_TRUE(found_cache_warning);
}

// Test 11: No bloom filter should generate warning
TEST_F(ConfigValidatorTest, NoBloomFilterWarning) {
  Options options = GetValidOptions();

  BlockBasedTableOptions table_options;
  table_options.block_cache = NewLRUCache(512 * 1024 * 1024);
  table_options.filter_policy = nullptr;  // No bloom filter
  options.table_factory.reset(NewBlockBasedTableFactory(table_options));

  auto result =
      ConfigValidator::Validate(options, ValidationLevel::kPerformance);
  ASSERT_TRUE(result.IsValid());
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

// Test 12: Unusual level multiplier should generate warning
TEST_F(ConfigValidatorTest, UnusualLevelMultiplierWarning) {
  Options options = GetValidOptions();
  options.compaction_style = kCompactionStyleLevel;
  options.max_bytes_for_level_multiplier = 3;  // Unusual value

  auto result =
      ConfigValidator::Validate(options, ValidationLevel::kPerformance);
  ASSERT_TRUE(result.IsValid());
  ASSERT_TRUE(result.HasWarnings());
}

// Test 13: No compression should generate warning
TEST_F(ConfigValidatorTest, NoCompressionWarning) {
  Options options = GetValidOptions();
  options.compression = kNoCompression;
  options.compression_per_level.clear();

  auto result =
      ConfigValidator::Validate(options, ValidationLevel::kPerformance);
  ASSERT_TRUE(result.IsValid());
  ASSERT_TRUE(result.HasWarnings());
}

// Test 14: Validation with DB path for system resource checks
TEST_F(ConfigValidatorTest, ValidationWithDBPath) {
  Options options = GetValidOptions();

  auto result = ConfigValidator::Validate(
      options, test_dir_, ValidationLevel::kSystemResource);
  ASSERT_TRUE(result.IsValid());
}

// Test 15: Syntax-only validation should be fast
TEST_F(ConfigValidatorTest, SyntaxOnlyValidation) {
  Options options = GetValidOptions();

  auto result = ConfigValidator::Validate(options, ValidationLevel::kSyntax);
  ASSERT_TRUE(result.IsValid());
  // Syntax validation shouldn't have warnings
  ASSERT_FALSE(result.HasWarnings());
}

// Test 16: Basic validation (syntax + semantic)
TEST_F(ConfigValidatorTest, BasicValidation) {
  Options options = GetValidOptions();

  auto result = ConfigValidator::Validate(options, ValidationLevel::kBasic);
  ASSERT_TRUE(result.IsValid());
}

// Test 17: Custom validator registration
TEST_F(ConfigValidatorTest, CustomValidator) {
  Options options = GetValidOptions();

  // Register custom validator that always fails
  ConfigValidator::RegisterValidator(
      "test_validator",
      [](const Options& opts) { return Status::InvalidArgument("Test error"); });

  auto result = ConfigValidator::Validate(options, ValidationLevel::kFull);
  ASSERT_FALSE(result.IsValid());
  ASSERT_TRUE(result.status.ToString().find("test_validator") !=
              std::string::npos);

  // Clean up
  ConfigValidator::UnregisterValidator("test_validator");
}

// Test 18: Custom validator success
TEST_F(ConfigValidatorTest, CustomValidatorSuccess) {
  Options options = GetValidOptions();

  // Register custom validator that always succeeds
  ConfigValidator::RegisterValidator("test_validator_ok",
                                     [](const Options& opts) { return Status::OK(); });

  auto result = ConfigValidator::Validate(options, ValidationLevel::kFull);
  ASSERT_TRUE(result.IsValid());

  // Clean up
  ConfigValidator::ClearCustomValidators();
}

// Test 19: FIFO compaction validation
TEST_F(ConfigValidatorTest, FIFOCompactionValidation) {
  Options options = GetValidOptions();
  options.compaction_style = kCompactionStyleFIFO;
  options.num_levels = 1;
  options.compaction_options_fifo.max_table_files_size = 1024 * 1024 * 1024;

  auto result = ConfigValidator::Validate(options, ValidationLevel::kSemantic);
  ASSERT_TRUE(result.IsValid());
}

// Test 20: FIFO compaction with wrong num_levels should fail
TEST_F(ConfigValidatorTest, FIFOCompactionInvalidNumLevels) {
  Options options = GetValidOptions();
  options.compaction_style = kCompactionStyleFIFO;
  options.num_levels = 7;  // Should be 1 for FIFO

  auto result = ConfigValidator::Validate(options, ValidationLevel::kSemantic);
  ASSERT_FALSE(result.IsValid());
  ASSERT_TRUE(result.status.IsInvalidArgument());
}

// Test 21: min_write_buffer_number_to_merge validation
TEST_F(ConfigValidatorTest, MinWriteBufferNumberToMerge) {
  Options options = GetValidOptions();
  options.max_write_buffer_number = 3;
  options.min_write_buffer_number_to_merge = 5;  // > max_write_buffer_number

  auto result = ConfigValidator::Validate(options, ValidationLevel::kSyntax);
  ASSERT_FALSE(result.IsValid());
  ASSERT_TRUE(result.status.IsInvalidArgument());
}

// Test 22: Zero min_write_buffer_number_to_merge should fail
TEST_F(ConfigValidatorTest, ZeroMinWriteBufferNumberToMerge) {
  Options options = GetValidOptions();
  options.min_write_buffer_number_to_merge = 0;

  auto result = ConfigValidator::Validate(options, ValidationLevel::kSyntax);
  ASSERT_FALSE(result.IsValid());
  ASSERT_TRUE(result.status.IsInvalidArgument());
}

// Test 23: soft < hard pending compaction bytes
TEST_F(ConfigValidatorTest, PendingCompactionBytesLimit) {
  Options options = GetValidOptions();
  options.soft_pending_compaction_bytes_limit = 200 * 1024 * 1024 * 1024ULL;
  options.hard_pending_compaction_bytes_limit = 100 * 1024 * 1024 * 1024ULL;

  auto result = ConfigValidator::Validate(options, ValidationLevel::kSyntax);
  ASSERT_FALSE(result.IsValid());
  ASSERT_TRUE(result.status.IsInvalidArgument());
}

// Test 24: Very large write buffer should generate warning
TEST_F(ConfigValidatorTest, VeryLargeWriteBufferWarning) {
  Options options = GetValidOptions();
  options.write_buffer_size = 1 * 1024 * 1024 * 1024ULL;  // 1GB
  options.max_write_buffer_number = 5;                    // Total: 5GB

  auto result =
      ConfigValidator::Validate(options, ValidationLevel::kPerformance);
  ASSERT_TRUE(result.IsValid());
  ASSERT_TRUE(result.HasWarnings());
}

// Test 25: Too few background jobs should generate warning
TEST_F(ConfigValidatorTest, TooFewBackgroundJobsWarning) {
  Options options = GetValidOptions();
  options.max_background_jobs = 1;

  auto result =
      ConfigValidator::Validate(options, ValidationLevel::kPerformance);
  ASSERT_TRUE(result.IsValid());
  ASSERT_TRUE(result.HasWarnings());
}

// Test 26: Validate DBOptions and ColumnFamilyOptions separately
TEST_F(ConfigValidatorTest, SeparateOptionsValidation) {
  Options combined = GetValidOptions();
  DBOptions db_options(combined);
  ColumnFamilyOptions cf_options(combined);

  auto result = ConfigValidator::Validate(db_options, cf_options,
                                          ValidationLevel::kFull);
  ASSERT_TRUE(result.IsValid());
}

// Test 27: Very small write buffer size should fail
TEST_F(ConfigValidatorTest, VerySmallWriteBufferSize) {
  Options options = GetValidOptions();
  options.write_buffer_size = 512 * 1024;  // 512KB

  auto result = ConfigValidator::Validate(options, ValidationLevel::kSyntax);
  ASSERT_FALSE(result.IsValid());
  ASSERT_TRUE(result.status.IsInvalidArgument());
}

// Test 28: Suggestions should be present for some configs
TEST_F(ConfigValidatorTest, SuggestionsPresent) {
  Options options = GetValidOptions();
  options.rate_limiter = nullptr;

  auto result =
      ConfigValidator::Validate(options, ValidationLevel::kPerformance);
  ASSERT_TRUE(result.IsValid());
  ASSERT_TRUE(result.HasSuggestions());
}

}  // namespace ROCKSDB_NAMESPACE

int main(int argc, char** argv) {
  ROCKSDB_NAMESPACE::port::InstallStackTraceHandler();
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
