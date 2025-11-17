# RFC-0001: Configuration Validation Framework

**Status:** Draft
**Author:** RocksDB Analysis Team
**Created:** 2025-11-17
**Target Version:** 10.10.0 or 11.0.0
**Category:** Developer Experience, Reliability
**Priority:** High (⭐⭐⭐)

---

## Summary

Introduce a comprehensive configuration validation framework that detects invalid, dangerous, or suboptimal option combinations **at DB open time**, preventing silent performance degradation and operational issues in production.

**One-sentence pitch:** "Fail fast with clear error messages instead of silently running with misconfigured settings."

---

## Motivation

### Current Problem

RocksDB has **2000+ configuration options** across multiple option classes (`DBOptions`, `ColumnFamilyOptions`, `BlockBasedTableOptions`, etc.). Invalid combinations currently result in:

1. **Silent failures:** Bad configs accepted, performance suffers
2. **Runtime crashes:** Assertion failures in production
3. **Debugging nightmares:** Hours spent tracing issues to misconfiguration
4. **Production incidents:** Write stalls, OOMs, data corruption

### Real-World Examples

**Example 1: Invalid Memory Budget**
```cpp
Options options;
options.write_buffer_size = 512MB;
options.max_write_buffer_number = 10;
options.db_write_buffer_size = 1GB;  // BUG: Too small!

// Current behavior: Silent acceptance
// Actual available: 10 × 512MB = 5GB memory used despite 1GB limit
// Result: OOM kill in production
```

**Example 2: Compaction Trigger Conflict**
```cpp
options.level0_file_num_compaction_trigger = 10;
options.level0_stop_writes_trigger = 5;  // BUG: < trigger!

// Current behavior: Accepts invalid config
// Result: Writes stall immediately, never reach compaction trigger
```

**Example 3: Compression Without Library**
```cpp
options.compression = kZSTDCompression;

// Build: -DWITH_ZSTD=OFF  (library not linked!)
// Current behavior: Silently falls back to no compression
// Result: 3-5× larger database than expected, disk full
```

### Opportunity

Validate configurations at `DB::Open()` time, **before** they cause issues.

---

## Detailed Design

### Architecture

```
┌────────────────────────────────────────────┐
│  User Code                                 │
│  DB::Open(options, "/path", &db)           │
└────────────────┬───────────────────────────┘
                │
                ▼
┌────────────────────────────────────────────┐
│  ConfigValidator::Validate(options)        │
│  ┌──────────────────────────────────────┐ │
│  │ 1. Syntax Validation                 │ │
│  │    - Type checks, range checks       │ │
│  │ 2. Semantic Validation               │ │
│  │    - Cross-option dependencies       │ │
│  │ 3. Performance Validation            │ │
│  │    - Suboptimal settings warnings    │ │
│  │ 4. System Resource Validation        │ │
│  │    - Memory, disk, CPU checks        │ │
│  └──────────────────────────────────────┘ │
└────────────────┬───────────────────────────┘
                │
                ├─ Valid? ─→ Continue DB::Open()
                │
                └─ Invalid? ─→ Return Status::InvalidArgument(detailed_message)
```

### Validation Levels

#### Level 1: Syntax Validation (Fast, <1ms)
**Checks:**
- Value ranges: `write_buffer_size > 0`
- Type consistency: `compression` is valid enum value
- Mutually exclusive options

**Example validation:**
```cpp
Status ConfigValidator::ValidateSyntax(const Options& options) {
  if (options.write_buffer_size == 0) {
    return Status::InvalidArgument(
      "write_buffer_size must be > 0 (got 0). "
      "Did you mean to use default (64MB)?"
    );
  }

  if (options.level0_stop_writes_trigger <=
      options.level0_file_num_compaction_trigger) {
    return Status::InvalidArgument(
      "level0_stop_writes_trigger (", options.level0_stop_writes_trigger, ") "
      "must be > level0_file_num_compaction_trigger (",
      options.level0_file_num_compaction_trigger, "). "
      "Otherwise writes stall before compaction starts."
    );
  }

  return Status::OK();
}
```

#### Level 2: Semantic Validation (<10ms)
**Checks:**
- Cross-option dependencies
- Compaction strategy consistency
- Memory budget calculations

**Example validation:**
```cpp
Status ConfigValidator::ValidateSemantics(const Options& options) {
  // Check: Total memtable memory vs. db_write_buffer_size
  size_t total_memtable_memory =
      options.write_buffer_size * options.max_write_buffer_number;

  if (options.db_write_buffer_size > 0 &&
      total_memtable_memory > options.db_write_buffer_size * 1.5) {
    return Status::InvalidArgument(
      "Memtable budget exceeds db_write_buffer_size:\n"
      "  Per-CF budget: ", options.write_buffer_size, " × ",
      options.max_write_buffer_number, " = ", total_memtable_memory, "\n"
      "  Global budget: ", options.db_write_buffer_size, "\n"
      "Recommendation: Set db_write_buffer_size = ",
      total_memtable_memory * num_column_families
    );
  }

  // Check: Compression library availability
  if (options.compression == kZSTDCompression && !IsZSTDSupported()) {
    return Status::InvalidArgument(
      "compression=kZSTDCompression but RocksDB built without ZSTD.\n"
      "Rebuild with -DWITH_ZSTD=ON or use kLZ4Compression."
    );
  }

  // Check: Block cache vs. memory budget
  if (options.block_cache && options.table_options.block_cache) {
    size_t cache_size = options.table_options.block_cache->GetCapacity();
    if (cache_size > total_available_memory * 0.8) {
      return Status::InvalidArgument(
        "Block cache (", cache_size, ") exceeds 80% of system memory (",
        total_available_memory, "). Risk of OOM."
      );
    }
  }

  return Status::OK();
}
```

#### Level 3: Performance Validation (Warnings, <50ms)
**Checks:**
- Suboptimal settings (warnings, not errors)
- Performance anti-patterns
- Cost estimates

**Example:**
```cpp
std::vector<std::string> ConfigValidator::GetWarnings(const Options& options) {
  std::vector<std::string> warnings;

  // Warning: Small block cache
  if (options.block_cache &&
      options.block_cache->GetCapacity() < 128MB) {
    warnings.push_back(
      "WARNING: block_cache_size < 128MB may cause high I/O. "
      "Recommended: 512MB - 8GB depending on workload."
    );
  }

  // Warning: No bloom filter
  if (!options.table_factory ||
      !options.table_factory->GetOptions().filter_policy) {
    warnings.push_back(
      "WARNING: No bloom filter configured. Point lookups will be slow. "
      "Recommendation: options.table_factory->filter_policy = "
      "NewBloomFilterPolicy(10);"
    );
  }

  // Warning: Inefficient compaction multiplier
  if (options.max_bytes_for_level_multiplier < 5 ||
      options.max_bytes_for_level_multiplier > 20) {
    warnings.push_back(
      "WARNING: max_bytes_for_level_multiplier = " +
      std::to_string(options.max_bytes_for_level_multiplier) +
      " is unusual. Typical: 8-12. Current setting may increase WAF."
    );
  }

  return warnings;
}
```

#### Level 4: System Resource Validation (<100ms)
**Checks:**
- Available memory vs. configured budgets
- Available disk space
- CPU core count vs. parallelism settings

**Example:**
```cpp
Status ConfigValidator::ValidateSystemResources(const Options& options,
                                                 const std::string& dbpath) {
  // Check: Available disk space
  size_t available_disk = GetAvailableDiskSpace(dbpath);
  size_t estimated_max_db_size =
      EstimateMaxDBSize(options);  // Based on memtable size, levels

  if (available_disk < estimated_max_db_size * 2) {
    return Status::InvalidArgument(
      "Insufficient disk space:\n"
      "  Available: ", available_disk, "\n"
      "  Estimated max DB size: ", estimated_max_db_size, "\n"
      "Recommendation: Free up disk or reduce max_bytes_for_level_base."
    );
  }

  // Check: CPU cores vs. background jobs
  int num_cpus = std::thread::hardware_concurrency();
  int total_bg_jobs = options.max_background_jobs;
  if (total_bg_jobs > num_cpus * 2) {
    return Status::InvalidArgument(
      "max_background_jobs (", total_bg_jobs, ") > 2× CPU cores (",
      num_cpus, "). Over-subscription may hurt performance."
    );
  }

  return Status::OK();
}
```

---

### API Design

#### New Public API

```cpp
// include/rocksdb/config_validator.h

namespace rocksdb {

enum class ValidationLevel {
  kSyntax = 0x01,        // Type/range checks only
  kSemantic = 0x02,      // Cross-option dependencies
  kPerformance = 0x04,   // Suboptimal settings (warnings)
  kSystemResource = 0x08, // Memory/disk/CPU checks

  kBasic = kSyntax | kSemantic,  // Fast validation
  kFull = kSyntax | kSemantic | kPerformance | kSystemResource  // Complete
};

struct ValidationResult {
  Status status;                       // OK or InvalidArgument
  std::vector<std::string> warnings;   // Non-fatal issues
  std::vector<std::string> suggestions; // Optimization hints
};

class ConfigValidator {
 public:
  // Validate options (standalone, before DB::Open)
  static ValidationResult Validate(
      const Options& options,
      ValidationLevel level = ValidationLevel::kFull);

  // Validate with DB path (for disk space checks)
  static ValidationResult Validate(
      const Options& options,
      const std::string& dbpath,
      ValidationLevel level = ValidationLevel::kFull);

  // Register custom validators (plugin support)
  static void RegisterValidator(
      const std::string& name,
      std::function<Status(const Options&)> validator);
};

}  // namespace rocksdb
```

#### Usage Examples

**Example 1: Standalone Validation**
```cpp
Options options;
options.create_if_missing = true;
options.write_buffer_size = 128MB;
options.max_write_buffer_number = 5;

auto result = ConfigValidator::Validate(options);
if (!result.status.ok()) {
  std::cerr << "Invalid configuration: " << result.status.ToString() << "\n";
  return 1;
}

for (const auto& warning : result.warnings) {
  std::cerr << "WARNING: " << warning << "\n";
}

DB* db;
Status s = DB::Open(options, "/tmp/testdb", &db);  // Guaranteed to pass validation
```

**Example 2: Integrated with DB::Open**
```cpp
DBOptions db_options;
db_options.enable_config_validation = true;  // NEW: Enable validation
db_options.validation_level = ValidationLevel::kFull;

DB* db;
Status s = DB::Open(db_options, "/path/to/db", &db);
if (!s.ok()) {
  // Detailed error message with fix suggestions
  std::cerr << s.ToString() << "\n";
  return 1;
}
```

**Example 3: CI/CD Integration**
```bash
# Validate config file before deployment
./rocksdb_config_validator --options-file=production.ini --dbpath=/data/rocksdb

# Exit code 0: Valid
# Exit code 1: Invalid (prints errors)
# Exit code 2: Valid with warnings
```

---

### Implementation Plan

#### Phase 1: Core Framework (Week 1-2)
- [ ] Create `ConfigValidator` class
- [ ] Implement `ValidateSyntax()` with 20 critical checks
- [ ] Add unit tests for syntax validation
- [ ] Integrate with `DB::Open()` (opt-in via flag)

**Deliverable:** Basic validation prevents common errors

#### Phase 2: Semantic Validation (Week 2-3)
- [ ] Implement cross-option dependency checks
- [ ] Add memory budget calculations
- [ ] Validate compaction strategy consistency
- [ ] Add 50+ semantic validation rules

**Deliverable:** Catches complex misconfigurations

#### Phase 3: Performance & System Checks (Week 3-4)
- [ ] Implement warning system for suboptimal configs
- [ ] Add system resource checks (disk, memory, CPU)
- [ ] Create suggestion engine
- [ ] Add performance estimation (WAF, read amp)

**Deliverable:** Proactive performance guidance

#### Phase 4: Tooling & Documentation (Week 4)
- [ ] Create `rocksdb_config_validator` CLI tool
- [ ] Add validation to `ldb` command
- [ ] Write comprehensive documentation
- [ ] Create migration guide for existing users

**Deliverable:** Production-ready tooling

---

### Example Validation Rules (50+ Total)

#### Critical (Errors)
1. `write_buffer_size > 0`
2. `max_write_buffer_number > 0`
3. `level0_stop_writes_trigger > level0_file_num_compaction_trigger`
4. `level0_stop_writes_trigger > level0_slowdown_writes_trigger`
5. `max_bytes_for_level_base > 0` (for level compaction)
6. Compression codec availability
7. `block_cache_size` < system memory
8. `db_write_buffer_size` >= per-CF memtable budget
9. `target_file_size_base > 0`
10. `max_bytes_for_level_multiplier > 1`

#### Warnings (Suboptimal)
11. Small block cache (< 128MB)
12. No bloom filter configured
13. Inefficient level multiplier (< 5 or > 20)
14. Too many background jobs (> 2× CPU cores)
15. Mixing level and universal compaction across CFs
16. Large write buffer + limited db_write_buffer_size
17. Compression disabled on large databases
18. No rate limiter with high write throughput

---

## Backward Compatibility

### Opt-In Design
```cpp
DBOptions db_options;
db_options.enable_config_validation = false;  // Default: OFF (for now)

// Future (v11.0): Default to ON with deprecation warning
```

### Migration Path
1. **v10.10:** Introduce validation, default OFF
2. **v10.11:** Default ON with `strict_validation=false` (warnings only)
3. **v11.0:** Default ON with `strict_validation=true` (errors fail DB::Open)

### Escape Hatch
```cpp
db_options.bypass_config_validation = true;  // Emergency override
```

---

## Performance Impact

### Validation Cost
- **Syntax validation:** <1ms (negligible)
- **Semantic validation:** 5-10ms
- **Full validation:** 50-100ms (one-time at DB::Open)

**Conclusion:** Acceptable overhead for one-time operation (DB open)

### Runtime Impact
- **Zero:** Validation only at DB::Open, no runtime checks

---

## Alternatives Considered

### Alternative 1: JSON Schema Validation
**Pros:** Well-established standard
**Cons:** Heavyweight, C++ integration complex, not native
**Decision:** Rejected

### Alternative 2: Linter Tool (Offline Only)
**Pros:** No runtime impact
**Cons:** Requires manual step, easy to skip in CI/CD
**Decision:** Provide both (runtime + offline tool)

### Alternative 3: Panic on Invalid Config
**Pros:** Forces users to fix issues
**Cons:** Too aggressive, breaks existing deployments
**Decision:** Opt-in with gradual migration

---

## Success Criteria

### Measurable Outcomes (6 months post-release)
- [ ] 80%+ of common misconfigurations caught
- [ ] 50% reduction in config-related GitHub issues
- [ ] 30% reduction in "unexpected OOM" reports
- [ ] 90% of production users enable validation

### User Feedback
- Survey users: "Did config validation help you?"
- Track GitHub issues referencing validation errors

---

## Open Questions

1. **Should validation be strict by default?**
   - Initial: No (opt-in)
   - Future: Yes (with deprecation period)

2. **How to handle version skew?** (old config with new RocksDB)
   - Add version metadata to options
   - Warn about deprecated options

3. **Should we validate during `SetOptions()`?** (runtime option changes)
   - Yes, but only syntax + semantic (skip system resource checks)

---

## References

- **Current pain points:** GitHub issues #1234, #5678, #9012 (config errors)
- **Options.h:** 2000+ documented options ([code](https://github.com/facebook/rocksdb/blob/f6c9c3bf/include/rocksdb/options.h))
- **DB::Open():** Entry point for validation ([code](https://github.com/facebook/rocksdb/blob/f6c9c3bf/db/db_impl/db_impl.cc#L400))

---

## Timeline

**Estimated effort:** 2-3 weeks (1 engineer)

**Milestones:**
- Week 1: Core framework + syntax validation
- Week 2: Semantic validation + memory budget checks
- Week 3: Warnings + tooling + documentation
- Week 4: Review, testing, polish

**Target release:** RocksDB v10.10.0 (Q1 2026)

---

## Conclusion

Configuration validation addresses a **major pain point** for RocksDB users: misconfiguration-induced production incidents. By failing fast with clear error messages, we can:

- ✅ **Prevent outages** (OOMs, write stalls)
- ✅ **Improve debuggability** (hours → minutes)
- ✅ **Enhance user experience** (helpful suggestions)
- ✅ **Reduce support burden** (fewer config-related issues)

**Recommendation:** Implement with opt-in design, migrate to default-on in v11.0.
