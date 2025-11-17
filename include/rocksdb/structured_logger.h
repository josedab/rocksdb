//  Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).
//
// Structured logging support for RocksDB
// Provides JSON-formatted logging for better integration with log aggregation
// systems (ELK, Splunk, Datadog)

#pragma once

#include <memory>
#include <sstream>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

#include "rocksdb/env.h"

namespace ROCKSDB_NAMESPACE {

// Log output format configuration
enum class LogFormat {
  kText = 0,    // Traditional text format (backward compatible)
  kJSON = 1,    // Structured JSON format
  kLogfmt = 2,  // Logfmt format (key=value pairs)
};

// Simple JSON value type for structured logging
// Avoids external dependencies while providing necessary functionality
class JsonValue {
 public:
  using ValueType =
      std::variant<std::monostate, bool, int64_t, uint64_t, double, std::string>;

  JsonValue() : value_(std::monostate{}) {}
  explicit JsonValue(bool v) : value_(v) {}
  explicit JsonValue(int v) : value_(static_cast<int64_t>(v)) {}
  explicit JsonValue(int64_t v) : value_(v) {}
  explicit JsonValue(uint64_t v) : value_(v) {}
  explicit JsonValue(double v) : value_(v) {}
  explicit JsonValue(const std::string& v) : value_(v) {}
  explicit JsonValue(const char* v) : value_(std::string(v)) {}

  std::string ToString() const;

 private:
  ValueType value_;
};

// Builder class for constructing structured log entries
// Supports method chaining for convenient syntax
class StructuredLogBuilder {
 public:
  // Constructor: creates a new structured log entry
  // @param logger: Logger instance to write to
  // @param level: Log level (DEBUG, INFO, WARN, ERROR, FATAL)
  // @param component: Component name (e.g., "compaction", "wal", "memtable")
  // @param event: Event name (e.g., "started", "completed", "failed")
  StructuredLogBuilder(Logger* logger, InfoLogLevel level,
                       const std::string& component, const std::string& event);

  // Destructor: automatically emits the log entry if not already emitted
  ~StructuredLogBuilder();

  // Disable copy to avoid accidental double emission
  StructuredLogBuilder(const StructuredLogBuilder&) = delete;
  StructuredLogBuilder& operator=(const StructuredLogBuilder&) = delete;

  // Enable move semantics
  StructuredLogBuilder(StructuredLogBuilder&&) noexcept;
  StructuredLogBuilder& operator=(StructuredLogBuilder&&) noexcept;

  // Add a field to the log entry
  // Supports method chaining: builder.AddField("x", 1).AddField("y", 2)
  StructuredLogBuilder& AddField(const std::string& key, bool value);
  StructuredLogBuilder& AddField(const std::string& key, int value);
  StructuredLogBuilder& AddField(const std::string& key, int64_t value);
  StructuredLogBuilder& AddField(const std::string& key, uint64_t value);
  StructuredLogBuilder& AddField(const std::string& key, double value);
  StructuredLogBuilder& AddField(const std::string& key,
                                  const std::string& value);
  StructuredLogBuilder& AddField(const std::string& key, const char* value);

  // Add context fields (database path, column family name)
  StructuredLogBuilder& AddContext(const std::string& db_path,
                                    const std::string& cf_name = "default");

  // Emit the structured log entry
  // After calling Emit(), the builder is no longer valid
  void Emit();

 private:
  Logger* logger_;
  InfoLogLevel level_;
  std::string component_;
  std::string event_;
  std::unordered_map<std::string, JsonValue> fields_;
  bool emitted_;

  // Get the current log format from the logger
  LogFormat GetLogFormat() const;

  // Format the log entry based on the configured format
  std::string FormatAsJSON() const;
  std::string FormatAsLogfmt() const;
  std::string FormatAsText() const;

  // Helper to escape JSON strings
  static std::string EscapeJsonString(const std::string& str);

  // Helper to get log level name
  static const char* LogLevelName(InfoLogLevel level);
};

// Convenience macro for structured logging
// Usage:
//   LOG_STRUCTURED(logger, INFO_LEVEL, "compaction", "started")
//       .AddField("input_level", 1)
//       .AddField("output_level", 2)
//       .Emit();
#define LOG_STRUCTURED(logger, level, component, event) \
  if ((logger) && (logger)->ShouldLog(level))           \
  ROCKSDB_NAMESPACE::StructuredLogBuilder(logger, level, component, event)

}  // namespace ROCKSDB_NAMESPACE
