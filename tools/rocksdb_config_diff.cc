//  Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).
//
// Tool for comparing RocksDB configurations to detect drift and
// misconfigurations

#ifndef GFLAGS
#include <cstdio>
int main() {
  fprintf(stderr, "Please install gflags to run rocksdb_config_diff\n");
  return 1;
}
#else

#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "port/stack_trace.h"
#include "rocksdb/utilities/config_diff.h"
#include "util/gflags_compat.h"

using GFLAGS_NAMESPACE::ParseCommandLineFlags;
using GFLAGS_NAMESPACE::RegisterFlagValidator;
using GFLAGS_NAMESPACE::SetUsageMessage;

DEFINE_string(config1, "", "Path to first OPTIONS file (config A)");
DEFINE_string(config2, "", "Path to second OPTIONS file (config B)");
DEFINE_string(format, "text",
              "Output format: text, json, or html (default: text)");
DEFINE_string(output, "",
              "Output file path (default: stdout)");
DEFINE_string(min_severity, "info",
              "Minimum severity to report: critical, warning, or info "
              "(default: info)");
DEFINE_bool(exit_on_critical, false,
            "Exit with non-zero status if critical differences found "
            "(default: false)");
DEFINE_bool(ignore_unknown_options, true,
            "Ignore unknown options when loading configs (default: true)");

namespace ROCKSDB_NAMESPACE {

static bool ValidateNonEmpty(const char* flagname, const std::string& value) {
  if (value.empty()) {
    fprintf(stderr, "Error: --%s cannot be empty\n", flagname);
    return false;
  }
  return true;
}

DEFINE_validator(config1, &ValidateNonEmpty);
DEFINE_validator(config2, &ValidateNonEmpty);

static ReportFormat ParseReportFormat(const std::string& format_str) {
  if (format_str == "text") {
    return ReportFormat::kText;
  } else if (format_str == "json") {
    return ReportFormat::kJSON;
  } else if (format_str == "html") {
    return ReportFormat::kHTML;
  } else {
    fprintf(stderr, "Unknown format: %s, using text\n", format_str.c_str());
    return ReportFormat::kText;
  }
}

static ConfigDifference::Severity ParseMinSeverity(
    const std::string& severity_str) {
  if (severity_str == "critical") {
    return ConfigDifference::Severity::kCritical;
  } else if (severity_str == "warning") {
    return ConfigDifference::Severity::kWarning;
  } else if (severity_str == "info") {
    return ConfigDifference::Severity::kInfo;
  } else {
    fprintf(stderr, "Unknown severity: %s, using info\n",
            severity_str.c_str());
    return ConfigDifference::Severity::kInfo;
  }
}

int RunConfigDiff() {
  // Load first config
  DBOptions db_options_a;
  std::vector<ColumnFamilyDescriptor> cf_descs_a;

  ConfigOptions config_options;
  config_options.ignore_unknown_options = FLAGS_ignore_unknown_options;

  Status s = ConfigDiff::LoadConfig(config_options, FLAGS_config1,
                                    &db_options_a, &cf_descs_a);
  if (!s.ok()) {
    fprintf(stderr, "Error loading config1 from %s: %s\n",
            FLAGS_config1.c_str(), s.ToString().c_str());
    return 1;
  }

  // Load second config
  DBOptions db_options_b;
  std::vector<ColumnFamilyDescriptor> cf_descs_b;

  s = ConfigDiff::LoadConfig(config_options, FLAGS_config2, &db_options_b,
                             &cf_descs_b);
  if (!s.ok()) {
    fprintf(stderr, "Error loading config2 from %s: %s\n",
            FLAGS_config2.c_str(), s.ToString().c_str());
    return 1;
  }

  // Compare configurations
  auto diffs =
      ConfigDiff::Compare(db_options_a, cf_descs_a, db_options_b, cf_descs_b);

  // Filter by minimum severity if needed
  ConfigDifference::Severity min_severity = ParseMinSeverity(FLAGS_min_severity);
  if (min_severity != ConfigDifference::Severity::kInfo) {
    diffs = ConfigDiff::FilterBySeverity(diffs, min_severity);
  }

  // Generate report
  ReportFormat format = ParseReportFormat(FLAGS_format);
  std::string report = ConfigDiff::GenerateReport(diffs, format);

  // Output report
  if (FLAGS_output.empty()) {
    // Output to stdout
    std::cout << report;
  } else {
    // Output to file
    std::ofstream out_file(FLAGS_output);
    if (!out_file) {
      fprintf(stderr, "Error opening output file: %s\n",
              FLAGS_output.c_str());
      return 1;
    }
    out_file << report;
    out_file.close();
    std::cout << "Report written to: " << FLAGS_output << std::endl;
  }

  // Check exit conditions
  if (FLAGS_exit_on_critical) {
    size_t critical_count = 0;
    size_t warning_count = 0;
    size_t info_count = 0;
    ConfigDiff::CountBySeverity(diffs, &critical_count, &warning_count,
                                &info_count);

    if (critical_count > 0) {
      fprintf(stderr,
              "CRITICAL: Found %zu critical configuration difference(s)\n",
              critical_count);
      return 2;  // Exit code 2 for critical differences
    }
  }

  return 0;
}

}  // namespace ROCKSDB_NAMESPACE

int main(int argc, char** argv) {
  ROCKSDB_NAMESPACE::port::InstallStackTraceHandler();

  SetUsageMessage(std::string(
      "\nCompare two RocksDB OPTIONS files and report differences.\n"
      "\nUsage:\n"
      "  rocksdb_config_diff --config1=<path1> --config2=<path2> [options]\n"
      "\nExamples:\n"
      "  # Basic comparison with text output\n"
      "  rocksdb_config_diff --config1=/prod/OPTIONS "
      "--config2=/staging/OPTIONS\n"
      "\n"
      "  # Generate JSON report\n"
      "  rocksdb_config_diff --config1=/prod/OPTIONS "
      "--config2=/staging/OPTIONS --format=json\n"
      "\n"
      "  # Show only critical differences\n"
      "  rocksdb_config_diff --config1=/prod/OPTIONS "
      "--config2=/staging/OPTIONS --min_severity=critical\n"
      "\n"
      "  # CI/CD integration: exit with error on critical differences\n"
      "  rocksdb_config_diff --config1=/prod/OPTIONS "
      "--config2=/staging/OPTIONS --exit_on_critical\n"
      "\n"
      "  # Generate HTML report and save to file\n"
      "  rocksdb_config_diff --config1=/prod/OPTIONS "
      "--config2=/staging/OPTIONS --format=html --output=report.html\n"));

  ParseCommandLineFlags(&argc, &argv, true);

  return ROCKSDB_NAMESPACE::RunConfigDiff();
}

#endif  // GFLAGS
