# RFC-0009: Configuration Diff Tool

**Status:** Draft
**Author:** RocksDB Analysis Team
**Created:** 2025-11-17
**Target Version:** 10.10.0
**Category:** Developer Experience, Operations
**Priority:** Medium (⭐⭐)

---

## Summary

Create a tool to compare RocksDB configurations between environments (dev vs. prod), versions, or databases, catching configuration drift and mismatches before they cause issues.

**One-sentence pitch:** "Spot-check configs across environments—catch drift early."

---

## Motivation

### Current Problem

**Scenario:** Production incident
```
Dev environment: Fast, no stalls
Staging environment: Fast, no stalls
Production: Slow, frequent write stalls

Root cause: Production OPTIONS file has:
  level0_stop_writes_trigger = 12  (should be 36!)

Diagnosis time: 4 hours (manual config review)
```

**Pain points:**
- ✗ No easy way to compare configs
- ✗ Manual diff is error-prone (2000+ options)
- ✗ Configuration drift goes unnoticed
- ✗ Hard to validate config migrations

---

## Detailed Design

### Tool Architecture

```
┌─────────────────────────────────────────────────────┐
│ rocksdb_config_diff                                 │
│                                                      │
│ Input:                                              │
│   - OPTIONS file A                                  │
│   - OPTIONS file B                                  │
│   - Running DB instance                             │
│                                                      │
│ Output:                                             │
│   - Diff report (text/JSON/HTML)                    │
│   - Severity levels (critical/warning/info)         │
│   - Recommendations                                 │
└─────────────────────────────────────────────────────┘
```

### CLI Tool

```bash
# Compare two OPTIONS files
$ rocksdb_config_diff \
    --config1=/path/to/prod/OPTIONS \
    --config2=/path/to/staging/OPTIONS

Configuration Differences:
==========================

CRITICAL:
  level0_stop_writes_trigger: 12 (prod) vs. 36 (staging)
    → Production has LOWER stop trigger (more stalls likely)
    → Recommendation: Align to 36

WARNING:
  write_buffer_size: 64MB (prod) vs. 128MB (staging)
    → Production has SMALLER memtable (more frequent flushes)
    → Impact: +20% write amplification

INFO:
  max_background_jobs: 8 (prod) vs. 4 (staging)
    → Production has MORE parallelism (expected for larger machine)

Summary:
  1 CRITICAL difference
  1 WARNING
  1 INFO
```

### Programmatic API

```cpp
// include/rocksdb/utilities/config_diff.h

struct ConfigDifference {
  std::string option_name;
  std::string value_a;
  std::string value_b;

  enum class Severity {
    kInfo,      // Cosmetic difference
    kWarning,   // Potential performance impact
    kCritical   // Likely to cause issues
  };
  Severity severity;

  std::string explanation;
  std::string recommendation;
};

class ConfigDiff {
 public:
  // Load from OPTIONS files
  static Status LoadConfig(const std::string& path, Options* options);

  // Compare two configurations
  static std::vector<ConfigDifference> Compare(
      const Options& a,
      const Options& b);

  // Generate report
  static std::string GenerateReport(
      const std::vector<ConfigDifference>& diffs,
      ReportFormat format = ReportFormat::kText);
};
```

### Usage Example

```cpp
#include "rocksdb/utilities/config_diff.h"

Options prod_options, staging_options;
ConfigDiff::LoadConfig("/prod/OPTIONS", &prod_options);
ConfigDiff::LoadConfig("/staging/OPTIONS", &staging_options);

auto diffs = ConfigDiff::Compare(prod_options, staging_options);

// Print critical differences only
for (const auto& diff : diffs) {
  if (diff.severity == ConfigDifference::Severity::kCritical) {
    std::cout << "CRITICAL: " << diff.option_name << "\n"
              << "  Prod: " << diff.value_a << "\n"
              << "  Staging: " << diff.value_b << "\n"
              << "  Impact: " << diff.explanation << "\n"
              << "  Fix: " << diff.recommendation << "\n\n";
  }
}

// Generate HTML report for email
std::string html = ConfigDiff::GenerateReport(diffs, ReportFormat::kHTML);
SendEmail("config-drift@company.com", "Config Drift Detected", html);
```

---

## Features

### 1. Severity Classification

**Critical differences** (likely to cause issues):
- `level0_stop_writes_trigger` mismatch
- `write_buffer_size` differs by >2×
- Compression codecs unavailable in build
- Memory budget conflicts

**Warnings** (performance impact):
- `max_bytes_for_level_multiplier` differs
- Background thread count differs significantly
- Bloom filter bits_per_key differs

**Info** (cosmetic):
- Log level differences
- Statistics enabled/disabled
- Non-critical feature flags

### 2. Recommendation Engine

```cpp
class ConfigRecommendation {
 public:
  static std::string GetRecommendation(const ConfigDifference& diff) {
    if (diff.option_name == "level0_stop_writes_trigger") {
      int val_a = ParseInt(diff.value_a);
      int val_b = ParseInt(diff.value_b);

      if (val_a < val_b) {
        return "Increase to " + diff.value_b +
               " to reduce write stall frequency";
      } else {
        return "Lower value may cause more stalls. Investigate workload.";
      }
    }
    // ... more rules
  }
};
```

### 3. CI/CD Integration

```bash
#!/bin/bash
# Pre-deployment check

rocksdb_config_diff \
  --config1=staging/OPTIONS \
  --config2=prod/OPTIONS \
  --exit-on-critical

if [ $? -ne 0 ]; then
  echo "CRITICAL config differences detected. Aborting deployment."
  exit 1
fi

echo "Config validation passed."
```

### 4. Report Formats

**Text:**
```
Configuration Differences
=========================
CRITICAL: level0_stop_writes_trigger: 12 vs. 36
...
```

**JSON:**
```json
{
  "differences": [
    {
      "option": "level0_stop_writes_trigger",
      "value_a": "12",
      "value_b": "36",
      "severity": "CRITICAL",
      "explanation": "...",
      "recommendation": "..."
    }
  ]
}
```

**HTML:**
```html
<table>
  <tr class="critical">
    <td>level0_stop_writes_trigger</td>
    <td>12</td>
    <td>36</td>
    <td>...</td>
  </tr>
</table>
```

---

## Implementation

```cpp
std::vector<ConfigDifference> ConfigDiff::Compare(
    const Options& a,
    const Options& b) {
  std::vector<ConfigDifference> diffs;

  // Compare DBOptions
  CompareOption("create_if_missing", a.create_if_missing, b.create_if_missing, &diffs);
  CompareOption("write_buffer_size", a.write_buffer_size, b.write_buffer_size, &diffs);
  CompareOption("max_write_buffer_number", a.max_write_buffer_number,
                b.max_write_buffer_number, &diffs);
  // ... 2000+ more options

  // Analyze severity
  for (auto& diff : diffs) {
    diff.severity = ClassifySeverity(diff);
    diff.explanation = GenerateExplanation(diff);
    diff.recommendation = GetRecommendation(diff);
  }

  return diffs;
}

ConfigDifference::Severity ConfigDiff::ClassifySeverity(
    const ConfigDifference& diff) {
  // Critical: Options that affect write stalls
  static const std::set<std::string> critical_options = {
    "level0_stop_writes_trigger",
    "level0_slowdown_writes_trigger",
    "hard_pending_compaction_bytes_limit",
    "max_write_buffer_number"
  };

  if (critical_options.count(diff.option_name)) {
    return ConfigDifference::Severity::kCritical;
  }

  // Warning: Performance-impacting options
  static const std::set<std::string> warning_options = {
    "write_buffer_size",
    "max_bytes_for_level_base",
    "max_bytes_for_level_multiplier",
    "target_file_size_base"
  };

  if (warning_options.count(diff.option_name)) {
    return ConfigDifference::Severity::kWarning;
  }

  return ConfigDifference::Severity::kInfo;
}
```

---

## Use Cases

### 1. Pre-Deployment Validation
```bash
# CI pipeline
rocksdb_config_diff \
  --config1=staging/OPTIONS \
  --config2=prod/OPTIONS \
  --exit-on-critical || exit 1
```

### 2. Debugging Performance Issues
```bash
# Compare current config with known-good config
rocksdb_config_diff \
  --config1=current/OPTIONS \
  --config2=baseline/OPTIONS
```

### 3. Version Migration
```bash
# Check for option compatibility when upgrading RocksDB
rocksdb_config_diff \
  --config1=OPTIONS-v10.7 \
  --config2=OPTIONS-v10.8 \
  --show-deprecated
```

### 4. Multi-Datacenter Sync
```bash
# Ensure configs match across DCs
for dc in us-east us-west eu-central; do
  rocksdb_config_diff \
    --config1=configs/$dc/OPTIONS \
    --config2=configs/us-east/OPTIONS
done
```

---

## Implementation Plan

**Effort:** 1 week

- Day 1-2: Config parsing + diff logic
- Day 3: Severity classification + recommendations
- Day 4: CLI tool + report formats
- Day 5: Testing + documentation

---

## Performance Impact

**Overhead:** None (offline tool, not integrated into DB runtime)

---

## Success Criteria

- [ ] Detect 100% of critical misconfigurations
- [ ] Reduce config-related incidents by 90%
- [ ] <5 seconds to compare configs

---

## Conclusion

Configuration diff tool is a **quick win** preventing config drift:
- ✅ Simple implementation (1 week)
- ✅ Catches issues before deployment
- ✅ Reduces debugging time by hours
- ✅ CI/CD integration ready

**Recommendation:** Implement as standalone utility, integrate into deployment pipelines.
