//  Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).

#include "rocksdb/utilities/config_diff.h"

#include <string>
#include <vector>

#include "file/filename.h"
#include "options/options_parser.h"
#include "rocksdb/convenience.h"
#include "rocksdb/db.h"
#include "rocksdb/env.h"
#include "rocksdb/utilities/options_util.h"
#include "test_util/testharness.h"
#include "test_util/testutil.h"

namespace ROCKSDB_NAMESPACE {

class ConfigDiffTest : public testing::Test {
 public:
  ConfigDiffTest() {
    env_ = Env::Default();
    dbname_ = test::PerThreadDBPath("config_diff_test");
  }

 protected:
  Env* env_;
  std::string dbname_;
};

TEST_F(ConfigDiffTest, CompareIdenticalDBOptions) {
  DBOptions opt_a;
  opt_a.create_if_missing = true;
  opt_a.max_open_files = 1000;
  opt_a.max_background_jobs = 4;

  DBOptions opt_b = opt_a;

  auto diffs = ConfigDiff::CompareDBOptions(opt_a, opt_b);
  ASSERT_EQ(diffs.size(), 0);
}

TEST_F(ConfigDiffTest, CompareDifferentDBOptions) {
  DBOptions opt_a;
  opt_a.create_if_missing = true;
  opt_a.max_open_files = 1000;
  opt_a.max_background_jobs = 4;

  DBOptions opt_b;
  opt_b.create_if_missing = false;
  opt_b.max_open_files = 2000;
  opt_b.max_background_jobs = 8;

  auto diffs = ConfigDiff::CompareDBOptions(opt_a, opt_b);
  ASSERT_GT(diffs.size(), 0);

  // Check that differences are detected
  bool found_create_if_missing = false;
  bool found_max_open_files = false;
  bool found_max_background_jobs = false;

  for (const auto& diff : diffs) {
    if (diff.option_name == "create_if_missing") {
      found_create_if_missing = true;
      ASSERT_EQ(diff.value_a, "true");
      ASSERT_EQ(diff.value_b, "false");
    } else if (diff.option_name == "max_open_files") {
      found_max_open_files = true;
      ASSERT_EQ(diff.value_a, "1000");
      ASSERT_EQ(diff.value_b, "2000");
    } else if (diff.option_name == "max_background_jobs") {
      found_max_background_jobs = true;
      ASSERT_EQ(diff.value_a, "4");
      ASSERT_EQ(diff.value_b, "8");
    }
  }

  ASSERT_TRUE(found_create_if_missing);
  ASSERT_TRUE(found_max_open_files);
  ASSERT_TRUE(found_max_background_jobs);
}

TEST_F(ConfigDiffTest, CompareIdenticalColumnFamilyOptions) {
  ColumnFamilyOptions opt_a;
  opt_a.write_buffer_size = 64 * 1024 * 1024;
  opt_a.max_write_buffer_number = 3;
  opt_a.level0_stop_writes_trigger = 36;

  ColumnFamilyOptions opt_b = opt_a;

  auto diffs = ConfigDiff::CompareColumnFamilyOptions(opt_a, opt_b);
  ASSERT_EQ(diffs.size(), 0);
}

TEST_F(ConfigDiffTest, CompareDifferentColumnFamilyOptions) {
  ColumnFamilyOptions opt_a;
  opt_a.write_buffer_size = 64 * 1024 * 1024;
  opt_a.max_write_buffer_number = 3;
  opt_a.level0_stop_writes_trigger = 36;

  ColumnFamilyOptions opt_b;
  opt_b.write_buffer_size = 128 * 1024 * 1024;
  opt_b.max_write_buffer_number = 2;
  opt_b.level0_stop_writes_trigger = 12;

  auto diffs = ConfigDiff::CompareColumnFamilyOptions(opt_a, opt_b);
  ASSERT_GT(diffs.size(), 0);

  bool found_write_buffer_size = false;
  bool found_max_write_buffer_number = false;
  bool found_level0_stop_writes_trigger = false;

  for (const auto& diff : diffs) {
    if (diff.option_name == "write_buffer_size") {
      found_write_buffer_size = true;
    } else if (diff.option_name == "max_write_buffer_number") {
      found_max_write_buffer_number = true;
    } else if (diff.option_name == "level0_stop_writes_trigger") {
      found_level0_stop_writes_trigger = true;
    }
  }

  ASSERT_TRUE(found_write_buffer_size);
  ASSERT_TRUE(found_max_write_buffer_number);
  ASSERT_TRUE(found_level0_stop_writes_trigger);
}

TEST_F(ConfigDiffTest, SeverityClassification) {
  ColumnFamilyOptions opt_a;
  opt_a.level0_stop_writes_trigger = 36;  // Critical option
  opt_a.write_buffer_size = 64 * 1024 * 1024;  // Warning option
  opt_a.report_bg_io_stats = false;  // Info option

  ColumnFamilyOptions opt_b;
  opt_b.level0_stop_writes_trigger = 12;
  opt_b.write_buffer_size = 128 * 1024 * 1024;
  opt_b.report_bg_io_stats = true;

  auto diffs = ConfigDiff::CompareColumnFamilyOptions(opt_a, opt_b);

  bool found_critical = false;
  bool found_warning = false;
  bool found_info = false;

  for (const auto& diff : diffs) {
    if (diff.option_name == "level0_stop_writes_trigger") {
      ASSERT_EQ(diff.severity, ConfigDifference::Severity::kCritical);
      ASSERT_FALSE(diff.explanation.empty());
      ASSERT_FALSE(diff.recommendation.empty());
      found_critical = true;
    } else if (diff.option_name == "write_buffer_size") {
      ASSERT_EQ(diff.severity, ConfigDifference::Severity::kWarning);
      ASSERT_FALSE(diff.explanation.empty());
      ASSERT_FALSE(diff.recommendation.empty());
      found_warning = true;
    } else if (diff.option_name == "report_bg_io_stats") {
      ASSERT_EQ(diff.severity, ConfigDifference::Severity::kInfo);
      found_info = true;
    }
  }

  ASSERT_TRUE(found_critical);
  ASSERT_TRUE(found_warning);
  ASSERT_TRUE(found_info);
}

TEST_F(ConfigDiffTest, CountBySeverity) {
  ColumnFamilyOptions opt_a;
  opt_a.level0_stop_writes_trigger = 36;  // Critical
  opt_a.disable_auto_compactions = false;  // Critical
  opt_a.write_buffer_size = 64 * 1024 * 1024;  // Warning
  opt_a.max_bytes_for_level_base = 256 * 1024 * 1024;  // Warning
  opt_a.report_bg_io_stats = false;  // Info

  ColumnFamilyOptions opt_b;
  opt_b.level0_stop_writes_trigger = 12;
  opt_b.disable_auto_compactions = true;
  opt_b.write_buffer_size = 128 * 1024 * 1024;
  opt_b.max_bytes_for_level_base = 512 * 1024 * 1024;
  opt_b.report_bg_io_stats = true;

  auto diffs = ConfigDiff::CompareColumnFamilyOptions(opt_a, opt_b);

  size_t critical_count = 0;
  size_t warning_count = 0;
  size_t info_count = 0;

  ConfigDiff::CountBySeverity(diffs, &critical_count, &warning_count,
                              &info_count);

  ASSERT_EQ(critical_count, 2);
  ASSERT_EQ(warning_count, 2);
  ASSERT_GE(info_count, 1);  // At least 1 info difference
}

TEST_F(ConfigDiffTest, FilterBySeverity) {
  ColumnFamilyOptions opt_a;
  opt_a.level0_stop_writes_trigger = 36;  // Critical
  opt_a.write_buffer_size = 64 * 1024 * 1024;  // Warning
  opt_a.report_bg_io_stats = false;  // Info

  ColumnFamilyOptions opt_b;
  opt_b.level0_stop_writes_trigger = 12;
  opt_b.write_buffer_size = 128 * 1024 * 1024;
  opt_b.report_bg_io_stats = true;

  auto all_diffs = ConfigDiff::CompareColumnFamilyOptions(opt_a, opt_b);

  // Filter to critical only
  auto critical_diffs = ConfigDiff::FilterBySeverity(
      all_diffs, ConfigDifference::Severity::kCritical);

  for (const auto& diff : critical_diffs) {
    ASSERT_EQ(diff.severity, ConfigDifference::Severity::kCritical);
  }

  // Filter to warning and above
  auto warning_and_critical = ConfigDiff::FilterBySeverity(
      all_diffs, ConfigDifference::Severity::kWarning);

  for (const auto& diff : warning_and_critical) {
    ASSERT_TRUE(diff.severity == ConfigDifference::Severity::kCritical ||
                diff.severity == ConfigDifference::Severity::kWarning);
  }
}

TEST_F(ConfigDiffTest, GenerateTextReport) {
  ColumnFamilyOptions opt_a;
  opt_a.level0_stop_writes_trigger = 36;
  opt_a.write_buffer_size = 64 * 1024 * 1024;

  ColumnFamilyOptions opt_b;
  opt_b.level0_stop_writes_trigger = 12;
  opt_b.write_buffer_size = 128 * 1024 * 1024;

  auto diffs = ConfigDiff::CompareColumnFamilyOptions(opt_a, opt_b);

  std::string report =
      ConfigDiff::GenerateReport(diffs, ReportFormat::kText);

  ASSERT_FALSE(report.empty());
  ASSERT_NE(report.find("Configuration Differences"), std::string::npos);
  ASSERT_NE(report.find("level0_stop_writes_trigger"), std::string::npos);
  ASSERT_NE(report.find("CRITICAL"), std::string::npos);
}

TEST_F(ConfigDiffTest, GenerateJsonReport) {
  ColumnFamilyOptions opt_a;
  opt_a.level0_stop_writes_trigger = 36;

  ColumnFamilyOptions opt_b;
  opt_b.level0_stop_writes_trigger = 12;

  auto diffs = ConfigDiff::CompareColumnFamilyOptions(opt_a, opt_b);

  std::string report =
      ConfigDiff::GenerateReport(diffs, ReportFormat::kJSON);

  ASSERT_FALSE(report.empty());
  ASSERT_NE(report.find("\"differences\""), std::string::npos);
  ASSERT_NE(report.find("\"level0_stop_writes_trigger\""), std::string::npos);
  ASSERT_NE(report.find("\"CRITICAL\""), std::string::npos);
  ASSERT_NE(report.find("\"summary\""), std::string::npos);
}

TEST_F(ConfigDiffTest, GenerateHtmlReport) {
  ColumnFamilyOptions opt_a;
  opt_a.level0_stop_writes_trigger = 36;

  ColumnFamilyOptions opt_b;
  opt_b.level0_stop_writes_trigger = 12;

  auto diffs = ConfigDiff::CompareColumnFamilyOptions(opt_a, opt_b);

  std::string report =
      ConfigDiff::GenerateReport(diffs, ReportFormat::kHTML);

  ASSERT_FALSE(report.empty());
  ASSERT_NE(report.find("<!DOCTYPE html>"), std::string::npos);
  ASSERT_NE(report.find("<table>"), std::string::npos);
  ASSERT_NE(report.find("level0_stop_writes_trigger"), std::string::npos);
  ASSERT_NE(report.find("CRITICAL"), std::string::npos);
}

TEST_F(ConfigDiffTest, CompareFull) {
  DBOptions db_opt_a;
  db_opt_a.max_background_jobs = 4;

  DBOptions db_opt_b;
  db_opt_b.max_background_jobs = 8;

  std::vector<ColumnFamilyDescriptor> cf_descs_a;
  cf_descs_a.push_back(
      ColumnFamilyDescriptor(kDefaultColumnFamilyName, ColumnFamilyOptions()));
  cf_descs_a[0].options.write_buffer_size = 64 * 1024 * 1024;

  std::vector<ColumnFamilyDescriptor> cf_descs_b;
  cf_descs_b.push_back(
      ColumnFamilyDescriptor(kDefaultColumnFamilyName, ColumnFamilyOptions()));
  cf_descs_b[0].options.write_buffer_size = 128 * 1024 * 1024;

  auto diffs = ConfigDiff::Compare(db_opt_a, cf_descs_a, db_opt_b, cf_descs_b);

  ASSERT_GT(diffs.size(), 0);

  bool found_db_option = false;
  bool found_cf_option = false;

  for (const auto& diff : diffs) {
    if (diff.option_name == "max_background_jobs") {
      found_db_option = true;
    } else if (diff.option_name.find("write_buffer_size") != std::string::npos) {
      found_cf_option = true;
    }
  }

  ASSERT_TRUE(found_db_option);
  ASSERT_TRUE(found_cf_option);
}

TEST_F(ConfigDiffTest, LoadConfigAndCompare) {
  // Create two OPTIONS files with different configurations
  DBOptions db_opt_a;
  db_opt_a.create_if_missing = true;
  db_opt_a.max_background_jobs = 4;

  std::vector<std::string> cf_names_a = {kDefaultColumnFamilyName};
  std::vector<ColumnFamilyOptions> cf_opts_a(1);
  cf_opts_a[0].write_buffer_size = 64 * 1024 * 1024;
  cf_opts_a[0].level0_stop_writes_trigger = 36;

  const std::string kFileName1 = dbname_ + "/OPTIONS-test-1";
  ASSERT_OK(PersistRocksDBOptions(WriteOptions(), db_opt_a, cf_names_a,
                                  cf_opts_a, kFileName1,
                                  env_->GetFileSystem().get()));

  DBOptions db_opt_b;
  db_opt_b.create_if_missing = true;
  db_opt_b.max_background_jobs = 8;

  std::vector<std::string> cf_names_b = {kDefaultColumnFamilyName};
  std::vector<ColumnFamilyOptions> cf_opts_b(1);
  cf_opts_b[0].write_buffer_size = 128 * 1024 * 1024;
  cf_opts_b[0].level0_stop_writes_trigger = 12;

  const std::string kFileName2 = dbname_ + "/OPTIONS-test-2";
  ASSERT_OK(PersistRocksDBOptions(WriteOptions(), db_opt_b, cf_names_b,
                                  cf_opts_b, kFileName2,
                                  env_->GetFileSystem().get()));

  // Load and compare
  DBOptions loaded_a, loaded_b;
  std::vector<ColumnFamilyDescriptor> cf_descs_a, cf_descs_b;

  ASSERT_OK(ConfigDiff::LoadConfig(kFileName1, &loaded_a, &cf_descs_a));
  ASSERT_OK(ConfigDiff::LoadConfig(kFileName2, &loaded_b, &cf_descs_b));

  auto diffs =
      ConfigDiff::Compare(loaded_a, cf_descs_a, loaded_b, cf_descs_b);

  ASSERT_GT(diffs.size(), 0);

  // Verify critical difference is detected
  bool found_critical = false;
  for (const auto& diff : diffs) {
    if (diff.option_name.find("level0_stop_writes_trigger") !=
        std::string::npos) {
      ASSERT_EQ(diff.severity, ConfigDifference::Severity::kCritical);
      found_critical = true;
    }
  }
  ASSERT_TRUE(found_critical);

  // Clean up
  ASSERT_OK(DestroyDB(dbname_, Options(loaded_a, cf_opts_a[0])));
}

TEST_F(ConfigDiffTest, EmptyDiffReport) {
  std::vector<ConfigDifference> empty_diffs;

  std::string text_report =
      ConfigDiff::GenerateReport(empty_diffs, ReportFormat::kText);
  ASSERT_NE(text_report.find("No configuration differences found"),
            std::string::npos);

  std::string json_report =
      ConfigDiff::GenerateReport(empty_diffs, ReportFormat::kJSON);
  ASSERT_NE(json_report.find("\"total\": 0"), std::string::npos);

  std::string html_report =
      ConfigDiff::GenerateReport(empty_diffs, ReportFormat::kHTML);
  ASSERT_NE(html_report.find("No configuration differences found"),
            std::string::npos);
}

}  // namespace ROCKSDB_NAMESPACE

int main(int argc, char** argv) {
  ROCKSDB_NAMESPACE::port::InstallStackTraceHandler();
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
