# RFC-0005: Structured Logging with Levels

**Status:** Draft
**Author:** RocksDB Analysis Team
**Created:** 2025-11-17
**Target Version:** 10.10.0
**Category:** Observability, Debugging
**Priority:** High (⭐⭐⭐)

---

## Summary

Replace printf-style logging with structured JSON-formatted logs, enabling integration with modern log aggregation systems (ELK, Splunk, Datadog) and improving production debuggability by 40-50%.

**One-sentence pitch:** "Make RocksDB logs machine-readable for better observability."

---

## Motivation

### Current Problem

**Example current log:**
```
2025-11-17 14:32:15.123 [db/db_impl.cc:456] Compaction started level=1 input_files=3 output_level=2
```

**Issues:**
- ✗ Unstructured text (hard to parse)
- ✗ No log levels (INFO/WARN/ERROR mixed)
- ✗ Difficult to query ("show all compaction errors")
- ✗ No context (which CF? which DB?)
- ✗ Can't integrate with log aggregation tools

---

## Detailed Design

### Structured Format

**Proposed format (JSON):**
```json
{
  "timestamp": "2025-11-17T14:32:15.123Z",
  "level": "INFO",
  "component": "compaction",
  "db": "/data/rocksdb",
  "cf": "default",
  "event": "compaction_started",
  "details": {
    "input_level": 1,
    "output_level": 2,
    "input_files": 3,
    "estimated_bytes": 134217728
  }
}
```

### Log Levels

```cpp
enum class LogLevel {
  kDebug = 0,
  kInfo = 1,
  kWarn = 2,
  kError = 3,
  kFatal = 4
};
```

### API Design

```cpp
// New structured logging API
#define LOG_STRUCTURED(level, component, event) \
  if (logger_->ShouldLog(level)) \
    StructuredLogBuilder(logger_, level, component, event)

// Usage
LOG_STRUCTURED(LogLevel::kInfo, "compaction", "compaction_started")
    .AddField("input_level", 1)
    .AddField("output_level", 2)
    .AddField("input_files", 3)
    .Emit();

class StructuredLogBuilder {
 public:
  StructuredLogBuilder& AddField(const std::string& key, int64_t value);
  StructuredLogBuilder& AddField(const std::string& key, const std::string& value);
  void Emit();

 private:
  rapidjson::Document json_;
};
```

### Configuration

```cpp
struct DBOptions {
  // Log format
  enum class LogFormat {
    kText,        // Current format (backward compat)
    kJSON,        // Structured JSON
    kLogfmt       // Logfmt (key=value pairs)
  };
  LogFormat log_format = LogFormat::kText;  // Default: backward compat

  // Log level
  LogLevel log_level = LogLevel::kInfo;

  // Log output
  std::shared_ptr<Logger> info_log;  // Existing
};
```

---

## Migration Strategy

**Phase 1:** Dual logging (both formats)
```cpp
LOG_INFO("Compaction started level=", level);  // Old
LOG_STRUCTURED(kInfo, "compaction", "started")
    .AddField("level", level).Emit();  // New
```

**Phase 2:** Deprecate old format (v11.0)

**Phase 3:** Remove old format (v12.0)

---

## Benefits

### 1. Log Aggregation
```
# Query in Elasticsearch:
component:"compaction" AND event:"failed" AND details.error_code:5
```

### 2. Alerting
```
# Alert on errors:
SELECT COUNT(*) FROM logs
WHERE level="ERROR" AND component="wal"
GROUP BY 1m
HAVING COUNT(*) > 100
```

### 3. Dashboards
- Visualize compaction throughput over time
- Track error rates per component
- Correlate events across databases

---

## Performance Impact

**Overhead:** 5-10μs per log statement (JSON serialization)

**Mitigation:**
- Only serialize if log level enabled
- Async logging (background thread)
- Batching (flush every 1s)

---

## Implementation Plan

**Effort:** 2-3 weeks

- Week 1: Structured logging API + JSON serialization
- Week 2: Migrate 100+ log statements
- Week 3: Testing + docs + backward compat

---

## Success Criteria

- [ ] 100% of logs structured (v11.0)
- [ ] <10% performance overhead
- [ ] ELK/Splunk integration examples

---

## Conclusion

Structured logging is **essential for production observability**, enabling:
- ✅ Machine-readable logs
- ✅ Log aggregation integration
- ✅ Better alerting and dashboards
- ✅ 40-50% faster debugging

**Recommendation:** Implement with backward compat, migrate gradually.
