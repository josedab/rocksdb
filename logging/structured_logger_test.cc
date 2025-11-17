//  Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).

#include "rocksdb/structured_logger.h"

#include <sstream>
#include <string>

#include "logging/logging.h"
#include "port/port.h"
#include "rocksdb/env.h"
#include "test_util/testharness.h"
#include "test_util/testutil.h"

namespace ROCKSDB_NAMESPACE {

// Custom logger that captures log output for testing
class CaptureLogger : public Logger {
 public:
  using Logger::Logger;

  void Logv(const char* format, va_list ap) override {
    char buffer[4096];
    vsnprintf(buffer, sizeof(buffer), format, ap);
    captured_logs_.push_back(std::string(buffer));
  }

  void Logv(const InfoLogLevel log_level, const char* format,
            va_list ap) override {
    Logv(format, ap);
  }

  const std::vector<std::string>& GetCapturedLogs() const {
    return captured_logs_;
  }

  void ClearLogs() { captured_logs_.clear(); }

  std::string GetLastLog() const {
    if (captured_logs_.empty()) {
      return "";
    }
    return captured_logs_.back();
  }

 private:
  std::vector<std::string> captured_logs_;
};

class StructuredLoggerTest : public testing::Test {
 public:
  StructuredLoggerTest() {
    logger_ = std::make_shared<CaptureLogger>(InfoLogLevel::DEBUG_LEVEL);
  }

  std::shared_ptr<CaptureLogger> logger_;
};

TEST_F(StructuredLoggerTest, BasicJSONLog) {
  LOG_STRUCTURED(logger_.get(), InfoLogLevel::INFO_LEVEL, "test", "event")
      .AddField("key", "value")
      .Emit();

  std::string log = logger_->GetLastLog();

  // Verify JSON structure
  ASSERT_NE(log.find("\"timestamp\""), std::string::npos);
  ASSERT_NE(log.find("\"level\":\"INFO\""), std::string::npos);
  ASSERT_NE(log.find("\"component\":\"test\""), std::string::npos);
  ASSERT_NE(log.find("\"event\":\"event\""), std::string::npos);
  ASSERT_NE(log.find("\"details\""), std::string::npos);
  ASSERT_NE(log.find("\"key\":\"value\""), std::string::npos);
}

TEST_F(StructuredLoggerTest, MultipleFields) {
  LOG_STRUCTURED(logger_.get(), InfoLogLevel::INFO_LEVEL, "compaction",
                 "started")
      .AddField("input_level", 1)
      .AddField("output_level", 2)
      .AddField("input_files", 3)
      .Emit();

  std::string log = logger_->GetLastLog();

  ASSERT_NE(log.find("\"component\":\"compaction\""), std::string::npos);
  ASSERT_NE(log.find("\"event\":\"started\""), std::string::npos);
  ASSERT_NE(log.find("\"input_level\":1"), std::string::npos);
  ASSERT_NE(log.find("\"output_level\":2"), std::string::npos);
  ASSERT_NE(log.find("\"input_files\":3"), std::string::npos);
}

TEST_F(StructuredLoggerTest, VariousDataTypes) {
  LOG_STRUCTURED(logger_.get(), InfoLogLevel::INFO_LEVEL, "test", "datatypes")
      .AddField("bool_true", true)
      .AddField("bool_false", false)
      .AddField("int_val", 42)
      .AddField("int64_val", static_cast<int64_t>(1234567890123LL))
      .AddField("uint64_val", static_cast<uint64_t>(9876543210987ULL))
      .AddField("double_val", 3.14159)
      .AddField("string_val", "hello")
      .AddField("cstring_val", "world")
      .Emit();

  std::string log = logger_->GetLastLog();

  ASSERT_NE(log.find("\"bool_true\":true"), std::string::npos);
  ASSERT_NE(log.find("\"bool_false\":false"), std::string::npos);
  ASSERT_NE(log.find("\"int_val\":42"), std::string::npos);
  ASSERT_NE(log.find("\"int64_val\":1234567890123"), std::string::npos);
  ASSERT_NE(log.find("\"uint64_val\":9876543210987"), std::string::npos);
  ASSERT_NE(log.find("\"double_val\":3.14159"), std::string::npos);
  ASSERT_NE(log.find("\"string_val\":\"hello\""), std::string::npos);
  ASSERT_NE(log.find("\"cstring_val\":\"world\""), std::string::npos);
}

TEST_F(StructuredLoggerTest, LogLevels) {
  // Test DEBUG level
  LOG_STRUCTURED(logger_.get(), InfoLogLevel::DEBUG_LEVEL, "test", "debug")
      .Emit();
  ASSERT_NE(logger_->GetLastLog().find("\"level\":\"DEBUG\""),
            std::string::npos);

  // Test INFO level
  LOG_STRUCTURED(logger_.get(), InfoLogLevel::INFO_LEVEL, "test", "info")
      .Emit();
  ASSERT_NE(logger_->GetLastLog().find("\"level\":\"INFO\""),
            std::string::npos);

  // Test WARN level
  LOG_STRUCTURED(logger_.get(), InfoLogLevel::WARN_LEVEL, "test", "warn")
      .Emit();
  ASSERT_NE(logger_->GetLastLog().find("\"level\":\"WARN\""),
            std::string::npos);

  // Test ERROR level
  LOG_STRUCTURED(logger_.get(), InfoLogLevel::ERROR_LEVEL, "test", "error")
      .Emit();
  ASSERT_NE(logger_->GetLastLog().find("\"level\":\"ERROR\""),
            std::string::npos);

  // Test FATAL level
  LOG_STRUCTURED(logger_.get(), InfoLogLevel::FATAL_LEVEL, "test", "fatal")
      .Emit();
  ASSERT_NE(logger_->GetLastLog().find("\"level\":\"FATAL\""),
            std::string::npos);
}

TEST_F(StructuredLoggerTest, AddContext) {
  LOG_STRUCTURED(logger_.get(), InfoLogLevel::INFO_LEVEL, "test", "context")
      .AddContext("/data/rocksdb", "my_cf")
      .AddField("extra", "field")
      .Emit();

  std::string log = logger_->GetLastLog();

  ASSERT_NE(log.find("\"db\":\"/data/rocksdb\""), std::string::npos);
  ASSERT_NE(log.find("\"cf\":\"my_cf\""), std::string::npos);
  ASSERT_NE(log.find("\"extra\":\"field\""), std::string::npos);
}

TEST_F(StructuredLoggerTest, AutoEmitOnDestruction) {
  size_t initial_count = logger_->GetCapturedLogs().size();

  {
    // Create a log builder but don't call Emit()
    LOG_STRUCTURED(logger_.get(), InfoLogLevel::INFO_LEVEL, "test", "auto")
        .AddField("auto_emit", true);
    // Should auto-emit when going out of scope
  }

  // Verify log was emitted
  ASSERT_EQ(logger_->GetCapturedLogs().size(), initial_count + 1);
  ASSERT_NE(logger_->GetLastLog().find("\"auto_emit\":true"),
            std::string::npos);
}

TEST_F(StructuredLoggerTest, JSONStringEscaping) {
  LOG_STRUCTURED(logger_.get(), InfoLogLevel::INFO_LEVEL, "test", "escape")
      .AddField("quote", "value with \"quotes\"")
      .AddField("backslash", "value with \\ backslash")
      .AddField("newline", "value with \n newline")
      .AddField("tab", "value with \t tab")
      .Emit();

  std::string log = logger_->GetLastLog();

  // Verify proper escaping
  ASSERT_NE(log.find("\\\"quotes\\\""), std::string::npos);
  ASSERT_NE(log.find("\\\\"), std::string::npos);
  ASSERT_NE(log.find("\\n"), std::string::npos);
  ASSERT_NE(log.find("\\t"), std::string::npos);
}

TEST_F(StructuredLoggerTest, EmptyFields) {
  LOG_STRUCTURED(logger_.get(), InfoLogLevel::INFO_LEVEL, "test", "empty")
      .Emit();

  std::string log = logger_->GetLastLog();

  // Should still have basic structure even with no fields
  ASSERT_NE(log.find("\"timestamp\""), std::string::npos);
  ASSERT_NE(log.find("\"level\":\"INFO\""), std::string::npos);
  ASSERT_NE(log.find("\"component\":\"test\""), std::string::npos);
  ASSERT_NE(log.find("\"event\":\"empty\""), std::string::npos);
}

TEST_F(StructuredLoggerTest, MethodChaining) {
  // Test that method chaining works correctly
  LOG_STRUCTURED(logger_.get(), InfoLogLevel::INFO_LEVEL, "test", "chain")
      .AddField("field1", 1)
      .AddField("field2", 2)
      .AddField("field3", 3)
      .AddContext("/db/path", "cf_name")
      .AddField("field4", 4)
      .Emit();

  std::string log = logger_->GetLastLog();

  ASSERT_NE(log.find("\"field1\":1"), std::string::npos);
  ASSERT_NE(log.find("\"field2\":2"), std::string::npos);
  ASSERT_NE(log.find("\"field3\":3"), std::string::npos);
  ASSERT_NE(log.find("\"field4\":4"), std::string::npos);
  ASSERT_NE(log.find("\"db\":\"/db/path\""), std::string::npos);
  ASSERT_NE(log.find("\"cf\":\"cf_name\""), std::string::npos);
}

TEST_F(StructuredLoggerTest, NullLogger) {
  // Should not crash with null logger
  Logger* null_logger = nullptr;
  LOG_STRUCTURED(null_logger, InfoLogLevel::INFO_LEVEL, "test", "null")
      .AddField("should", "not crash")
      .Emit();
  // If we get here without crashing, test passed
}

TEST_F(StructuredLoggerTest, LogLevelFiltering) {
  // Set logger to only log WARN and above
  auto filter_logger = std::make_shared<CaptureLogger>(InfoLogLevel::WARN_LEVEL);

  size_t initial_count = filter_logger->GetCapturedLogs().size();

  // DEBUG should be filtered out
  LOG_STRUCTURED(filter_logger.get(), InfoLogLevel::DEBUG_LEVEL, "test",
                 "debug")
      .Emit();
  ASSERT_EQ(filter_logger->GetCapturedLogs().size(), initial_count);

  // INFO should be filtered out
  LOG_STRUCTURED(filter_logger.get(), InfoLogLevel::INFO_LEVEL, "test", "info")
      .Emit();
  ASSERT_EQ(filter_logger->GetCapturedLogs().size(), initial_count);

  // WARN should be logged
  LOG_STRUCTURED(filter_logger.get(), InfoLogLevel::WARN_LEVEL, "test", "warn")
      .Emit();
  ASSERT_EQ(filter_logger->GetCapturedLogs().size(), initial_count + 1);

  // ERROR should be logged
  LOG_STRUCTURED(filter_logger.get(), InfoLogLevel::ERROR_LEVEL, "test",
                 "error")
      .Emit();
  ASSERT_EQ(filter_logger->GetCapturedLogs().size(), initial_count + 2);
}

TEST_F(StructuredLoggerTest, SpecialCharactersInComponentAndEvent) {
  LOG_STRUCTURED(logger_.get(), InfoLogLevel::INFO_LEVEL, "comp:sub",
                 "event-name")
      .AddField("key", "value")
      .Emit();

  std::string log = logger_->GetLastLog();

  ASSERT_NE(log.find("\"component\":\"comp:sub\""), std::string::npos);
  ASSERT_NE(log.find("\"event\":\"event-name\""), std::string::npos);
}

TEST_F(StructuredLoggerTest, LargeValues) {
  std::string large_string(1000, 'x');
  int64_t large_int = 9223372036854775807LL;  // max int64_t
  uint64_t large_uint = 18446744073709551615ULL;  // max uint64_t

  LOG_STRUCTURED(logger_.get(), InfoLogLevel::INFO_LEVEL, "test", "large")
      .AddField("large_string", large_string)
      .AddField("large_int", large_int)
      .AddField("large_uint", large_uint)
      .Emit();

  std::string log = logger_->GetLastLog();

  ASSERT_NE(log.find("\"large_string\""), std::string::npos);
  ASSERT_NE(log.find("9223372036854775807"), std::string::npos);
  ASSERT_NE(log.find("18446744073709551615"), std::string::npos);
}

}  // namespace ROCKSDB_NAMESPACE

int main(int argc, char** argv) {
  ROCKSDB_NAMESPACE::port::InstallStackTraceHandler();
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
