//  Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).

#include "rocksdb/structured_logger.h"

#include <chrono>
#include <iomanip>
#include <sstream>

#include "logging/logging.h"
#include "port/sys_time.h"

namespace ROCKSDB_NAMESPACE {

// JsonValue implementation
std::string JsonValue::ToString() const {
  return std::visit(
      [](auto&& arg) -> std::string {
        using T = std::decay_t<decltype(arg)>;
        if constexpr (std::is_same_v<T, std::monostate>) {
          return "null";
        } else if constexpr (std::is_same_v<T, bool>) {
          return arg ? "true" : "false";
        } else if constexpr (std::is_same_v<T, int64_t>) {
          return std::to_string(arg);
        } else if constexpr (std::is_same_v<T, uint64_t>) {
          return std::to_string(arg);
        } else if constexpr (std::is_same_v<T, double>) {
          std::ostringstream oss;
          oss << std::setprecision(15) << arg;
          return oss.str();
        } else if constexpr (std::is_same_v<T, std::string>) {
          return "\"" + StructuredLogBuilder::EscapeJsonString(arg) + "\"";
        } else {
          return "null";
        }
      },
      value_);
}

// StructuredLogBuilder implementation
StructuredLogBuilder::StructuredLogBuilder(Logger* logger, InfoLogLevel level,
                                           const std::string& component,
                                           const std::string& event)
    : logger_(logger),
      level_(level),
      component_(component),
      event_(event),
      emitted_(false) {}

StructuredLogBuilder::~StructuredLogBuilder() {
  // Auto-emit if not already emitted
  if (!emitted_ && logger_) {
    Emit();
  }
}

StructuredLogBuilder::StructuredLogBuilder(StructuredLogBuilder&& other) noexcept
    : logger_(other.logger_),
      level_(other.level_),
      component_(std::move(other.component_)),
      event_(std::move(other.event_)),
      fields_(std::move(other.fields_)),
      emitted_(other.emitted_) {
  other.logger_ = nullptr;
  other.emitted_ = true;  // Prevent double emission
}

StructuredLogBuilder& StructuredLogBuilder::operator=(
    StructuredLogBuilder&& other) noexcept {
  if (this != &other) {
    // Emit current log if not already emitted
    if (!emitted_ && logger_) {
      Emit();
    }

    logger_ = other.logger_;
    level_ = other.level_;
    component_ = std::move(other.component_);
    event_ = std::move(other.event_);
    fields_ = std::move(other.fields_);
    emitted_ = other.emitted_;

    other.logger_ = nullptr;
    other.emitted_ = true;
  }
  return *this;
}

StructuredLogBuilder& StructuredLogBuilder::AddField(const std::string& key,
                                                      bool value) {
  fields_[key] = JsonValue(value);
  return *this;
}

StructuredLogBuilder& StructuredLogBuilder::AddField(const std::string& key,
                                                      int value) {
  fields_[key] = JsonValue(value);
  return *this;
}

StructuredLogBuilder& StructuredLogBuilder::AddField(const std::string& key,
                                                      int64_t value) {
  fields_[key] = JsonValue(value);
  return *this;
}

StructuredLogBuilder& StructuredLogBuilder::AddField(const std::string& key,
                                                      uint64_t value) {
  fields_[key] = JsonValue(value);
  return *this;
}

StructuredLogBuilder& StructuredLogBuilder::AddField(const std::string& key,
                                                      double value) {
  fields_[key] = JsonValue(value);
  return *this;
}

StructuredLogBuilder& StructuredLogBuilder::AddField(const std::string& key,
                                                      const std::string& value) {
  fields_[key] = JsonValue(value);
  return *this;
}

StructuredLogBuilder& StructuredLogBuilder::AddField(const std::string& key,
                                                      const char* value) {
  fields_[key] = JsonValue(value);
  return *this;
}

StructuredLogBuilder& StructuredLogBuilder::AddContext(
    const std::string& db_path, const std::string& cf_name) {
  AddField("db", db_path);
  AddField("cf", cf_name);
  return *this;
}

void StructuredLogBuilder::Emit() {
  if (emitted_ || !logger_) {
    return;
  }

  emitted_ = true;

  // For now, always use JSON format
  // In a full implementation, this would check logger configuration
  LogFormat format = GetLogFormat();

  std::string message;
  switch (format) {
    case LogFormat::kJSON:
      message = FormatAsJSON();
      break;
    case LogFormat::kLogfmt:
      message = FormatAsLogfmt();
      break;
    case LogFormat::kText:
    default:
      message = FormatAsText();
      break;
  }

  // Use existing RocksDB logging infrastructure
  ROCKS_LOG_AT_LEVEL(logger_, level_, "%s", message.c_str());
}

LogFormat StructuredLogBuilder::GetLogFormat() const {
  // For now, default to JSON format
  // In a full implementation, this would check DBOptions::log_format
  // or a property on the Logger instance
  return LogFormat::kJSON;
}

std::string StructuredLogBuilder::FormatAsJSON() const {
  std::ostringstream oss;

  // Get current timestamp in ISO 8601 format
  auto now = std::chrono::system_clock::now();
  auto now_c = std::chrono::system_clock::to_time_t(now);
  auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                    now.time_since_epoch()) %
                1000;

  struct tm tm_buf;
#ifdef _WIN32
  gmtime_s(&tm_buf, &now_c);
#else
  gmtime_r(&now_c, &tm_buf);
#endif

  oss << "{\"timestamp\":\"" << std::put_time(&tm_buf, "%Y-%m-%dT%H:%M:%S")
      << "." << std::setfill('0') << std::setw(3) << now_ms.count() << "Z\""
      << ",\"level\":\"" << LogLevelName(level_) << "\""
      << ",\"component\":\"" << EscapeJsonString(component_) << "\""
      << ",\"event\":\"" << EscapeJsonString(event_) << "\"";

  // Add custom fields
  if (!fields_.empty()) {
    oss << ",\"details\":{";
    bool first = true;
    for (const auto& [key, value] : fields_) {
      if (!first) {
        oss << ",";
      }
      first = false;
      oss << "\"" << EscapeJsonString(key) << "\":" << value.ToString();
    }
    oss << "}";
  }

  oss << "}";
  return oss.str();
}

std::string StructuredLogBuilder::FormatAsLogfmt() const {
  std::ostringstream oss;

  // Get current timestamp
  auto now = std::chrono::system_clock::now();
  auto now_c = std::chrono::system_clock::to_time_t(now);

  struct tm tm_buf;
#ifdef _WIN32
  gmtime_s(&tm_buf, &now_c);
#else
  gmtime_r(&now_c, &tm_buf);
#endif

  oss << "ts=" << std::put_time(&tm_buf, "%Y-%m-%dT%H:%M:%SZ") << " level="
      << LogLevelName(level_) << " component=" << component_ << " event="
      << event_;

  // Add custom fields
  for (const auto& [key, value] : fields_) {
    oss << " " << key << "=" << value.ToString();
  }

  return oss.str();
}

std::string StructuredLogBuilder::FormatAsText() const {
  std::ostringstream oss;

  oss << "[" << LogLevelName(level_) << "] " << component_ << ":" << event_;

  // Add custom fields as key=value pairs
  for (const auto& [key, value] : fields_) {
    oss << " " << key << "=" << value.ToString();
  }

  return oss.str();
}

std::string StructuredLogBuilder::EscapeJsonString(const std::string& str) {
  std::ostringstream oss;
  for (char c : str) {
    switch (c) {
      case '"':
        oss << "\\\"";
        break;
      case '\\':
        oss << "\\\\";
        break;
      case '\b':
        oss << "\\b";
        break;
      case '\f':
        oss << "\\f";
        break;
      case '\n':
        oss << "\\n";
        break;
      case '\r':
        oss << "\\r";
        break;
      case '\t':
        oss << "\\t";
        break;
      default:
        if (c < 32) {
          // Escape control characters
          oss << "\\u" << std::hex << std::setw(4) << std::setfill('0')
              << static_cast<int>(c);
        } else {
          oss << c;
        }
        break;
    }
  }
  return oss.str();
}

const char* StructuredLogBuilder::LogLevelName(InfoLogLevel level) {
  switch (level) {
    case InfoLogLevel::DEBUG_LEVEL:
      return "DEBUG";
    case InfoLogLevel::INFO_LEVEL:
      return "INFO";
    case InfoLogLevel::WARN_LEVEL:
      return "WARN";
    case InfoLogLevel::ERROR_LEVEL:
      return "ERROR";
    case InfoLogLevel::FATAL_LEVEL:
      return "FATAL";
    case InfoLogLevel::HEADER_LEVEL:
      return "HEADER";
    default:
      return "UNKNOWN";
  }
}

}  // namespace ROCKSDB_NAMESPACE
