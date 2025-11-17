//  Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).
//
// Example demonstrating RocksDB structured logging feature
// Shows how to use JSON-formatted logs for better observability

#include <iostream>
#include <string>

#include "rocksdb/db.h"
#include "rocksdb/options.h"
#include "rocksdb/structured_logger.h"

using namespace ROCKSDB_NAMESPACE;

int main() {
  DB* db;
  Options options;

  // Configure database options
  options.create_if_missing = true;

  // IMPORTANT: Configure log format for structured logging
  // kText:   Traditional text format (default, backward compatible)
  // kJSON:   Structured JSON format (recommended for production)
  // kLogfmt: Logfmt key=value format
  options.log_format = LogFormat::kJSON;

  // Open database
  std::string db_path = "/tmp/structured_logging_example";
  Status s = DB::Open(options, db_path, &db);
  if (!s.ok()) {
    std::cerr << "Failed to open database: " << s.ToString() << std::endl;
    return 1;
  }

  // Get the logger instance
  Logger* logger = options.info_log.get();

  // Example 1: Basic structured logging
  // This will output a JSON log entry with timestamp, level, component, event
  LOG_STRUCTURED(logger, InfoLogLevel::INFO_LEVEL, "example", "basic_log")
      .AddField("message", "This is a basic structured log entry")
      .Emit();

  // Example 2: Structured logging with multiple fields
  // Demonstrates adding various data types
  LOG_STRUCTURED(logger, InfoLogLevel::INFO_LEVEL, "compaction", "started")
      .AddField("input_level", 1)
      .AddField("output_level", 2)
      .AddField("input_files", 3)
      .AddField("estimated_bytes", 134217728)
      .AddField("reason", "manual")
      .Emit();

  // Example 3: Adding context (database path and column family)
  LOG_STRUCTURED(logger, InfoLogLevel::INFO_LEVEL, "memtable", "flush_started")
      .AddContext(db_path, "default")
      .AddField("memtable_size", 67108864)
      .AddField("num_entries", 1000000)
      .Emit();

  // Example 4: Warning level log
  LOG_STRUCTURED(logger, InfoLogLevel::WARN_LEVEL, "write_buffer",
                 "approaching_limit")
      .AddField("current_size", 536870912)
      .AddField("max_size", 671088640)
      .AddField("usage_percent", 80.0)
      .Emit();

  // Example 5: Error level log
  LOG_STRUCTURED(logger, InfoLogLevel::ERROR_LEVEL, "io", "write_failed")
      .AddField("file_path", "/data/rocksdb/000123.sst")
      .AddField("error_code", 5)
      .AddField("error_message", "Input/output error")
      .Emit();

  // Example 6: Auto-emit (no explicit Emit() call)
  // The log is automatically emitted when the builder goes out of scope
  {
    LOG_STRUCTURED(logger, InfoLogLevel::DEBUG_LEVEL, "cache", "miss")
        .AddField("key", "user:12345")
        .AddField("cache_type", "block_cache");
    // Automatically emitted here when going out of scope
  }

  // Example 7: Complex event with many fields
  LOG_STRUCTURED(logger, InfoLogLevel::INFO_LEVEL, "compaction", "completed")
      .AddContext(db_path, "default")
      .AddField("input_level", 1)
      .AddField("output_level", 2)
      .AddField("input_files", 3)
      .AddField("output_files", 1)
      .AddField("input_bytes", 402653184)
      .AddField("output_bytes", 398458880)
      .AddField("duration_ms", 1234)
      .AddField("read_mb_per_sec", 325.6)
      .AddField("write_mb_per_sec", 321.4)
      .Emit();

  // Do some database operations
  s = db->Put(WriteOptions(), "key1", "value1");
  if (!s.ok()) {
    LOG_STRUCTURED(logger, InfoLogLevel::ERROR_LEVEL, "db", "put_failed")
        .AddField("key", "key1")
        .AddField("error", s.ToString())
        .Emit();
  }

  std::string value;
  s = db->Get(ReadOptions(), "key1", &value);
  if (s.ok()) {
    LOG_STRUCTURED(logger, InfoLogLevel::DEBUG_LEVEL, "db", "get_success")
        .AddField("key", "key1")
        .AddField("value_size", value.size())
        .Emit();
  }

  // Output format explanation:
  // When log_format = LogFormat::kJSON, each log line will be a JSON object:
  // {
  //   "timestamp": "2025-11-17T14:32:15.123Z",
  //   "level": "INFO",
  //   "component": "compaction",
  //   "event": "started",
  //   "details": {
  //     "input_level": 1,
  //     "output_level": 2,
  //     "input_files": 3,
  //     "estimated_bytes": 134217728,
  //     "reason": "manual"
  //   }
  // }
  //
  // When log_format = LogFormat::kLogfmt, the output will be:
  // ts=2025-11-17T14:32:15Z level=INFO component=compaction event=started
  // input_level=1 output_level=2 input_files=3 estimated_bytes=134217728
  // reason="manual"
  //
  // When log_format = LogFormat::kText (default), the output will be:
  // [INFO] compaction:started input_level=1 output_level=2 input_files=3
  // estimated_bytes=134217728 reason="manual"

  std::cout << "\nStructured logging example completed successfully!"
            << std::endl;
  std::cout << "Check the RocksDB log file (in " << db_path
            << ") for JSON-formatted log entries." << std::endl;
  std::cout << "\nBenefits of structured logging:" << std::endl;
  std::cout << "  - Machine-readable logs for automated parsing" << std::endl;
  std::cout << "  - Easy integration with log aggregation systems (ELK, "
               "Splunk, Datadog)"
            << std::endl;
  std::cout << "  - Queryable logs: filter by component, event, or any field"
            << std::endl;
  std::cout << "  - Better alerting and monitoring capabilities" << std::endl;
  std::cout << "  - Improved production debugging" << std::endl;

  delete db;
  return 0;
}
