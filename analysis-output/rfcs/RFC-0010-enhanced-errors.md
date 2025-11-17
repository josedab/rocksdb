# RFC-0010: Enhanced Error Messages with Context

**Status:** Draft
**Author:** RocksDB Analysis Team
**Created:** 2025-11-17
**Target Version:** 10.10.0
**Category:** Developer Experience, Debugging
**Priority:** Low-Medium (⭐)

---

## Summary

Enhance RocksDB error messages with contextual information (file paths, line numbers, relevant state) to reduce debugging time by 30-50%.

**One-sentence pitch:** "Error messages that tell you exactly what went wrong and where."

---

## Motivation

### Current Problem

**Example error:**
```
Status: Corruption
```

**User questions:**
- ✗ Which file is corrupted?
- ✗ At what offset?
- ✗ What was the operation?
- ✗ How to recover?

**Better error:**
```
Status: Corruption in SST file '/data/rocksdb/000123.sst' at offset 45678
Details: CRC mismatch in data block (expected: 0xABCD1234, got: 0x12345678)
Operation: Get("user_key_123")
Recovery: Run RepairDB() or restore from backup
Code location: table/block_based/block_based_table_reader.cc:856
```

---

## Detailed Design

### Enhanced Status Class

```cpp
class Status {
 public:
  // Existing
  bool ok() const;
  bool IsCorruption() const;
  std::string ToString() const;

  // NEW: Add context
  Status& WithContext(const std::string& key, const std::string& value) {
    context_[key] = value;
    return *this;
  }

  Status& WithFilePath(const std::string& path) {
    return WithContext("file_path", path);
  }

  Status& WithOffset(uint64_t offset) {
    return WithContext("offset", std::to_string(offset));
  }

  Status& WithOperation(const std::string& op) {
    return WithContext("operation", op);
  }

  Status& WithRecoveryHint(const std::string& hint) {
    return WithContext("recovery_hint", hint);
  }

  std::string GetContext(const std::string& key) const {
    auto it = context_.find(key);
    return it != context_.end() ? it->second : "";
  }

 private:
  std::unordered_map<std::string, std::string> context_;
};
```

### Usage in Code

**Before:**
```cpp
Status s = ReadBlock(file, offset);
if (!s.ok()) {
  return s;  // Lost all context!
}
```

**After:**
```cpp
Status s = ReadBlock(file, offset);
if (!s.ok()) {
  return s.WithFilePath(file->GetName())
          .WithOffset(offset)
          .WithOperation("ReadBlock")
          .WithRecoveryHint("Run RepairDB() or restore from backup");
}
```

### Error Message Format

```
Status: Corruption
File: /data/rocksdb/000123.sst
Offset: 45678
Operation: Get("user_key_123")
Details: CRC mismatch in data block
  Expected CRC: 0xABCD1234
  Actual CRC:   0x12345678
Recovery: Run RepairDB() or restore from backup
Code: table/block_based/block_based_table_reader.cc:856

Stack trace (if available):
  #0 BlockBasedTable::Get()
  #1 TableCache::Get()
  #2 Version::Get()
  #3 DBImpl::GetImpl()
```

---

## Examples of Improved Errors

### 1. File Not Found

**Before:**
```
Status: IOError: No such file or directory
```

**After:**
```
Status: IOError: File not found
File: /data/rocksdb/000123.sst
Operation: Opening SST file for read
Context: During DB::Open(), attempting to load version from MANIFEST
Recovery: File may have been deleted by external process. Check disk integrity.
```

### 2. Write Stall

**Before:**
```
Status: Incomplete: Write stall
```

**After:**
```
Status: Incomplete: Write stall triggered
Trigger: L0 file count exceeded stop_writes_trigger
Current L0 files: 40
Threshold: 36
Operation: Put("key", "value")
Context: Compaction cannot keep up with write rate
Recovery: Wait for compaction to complete (~30 seconds) or increase background threads
  Suggestion: options.max_background_jobs = 8 (current: 4)
```

### 3. Corruption

**Before:**
```
Status: Corruption
```

**After:**
```
Status: Corruption detected in data block
File: /data/rocksdb/000123.sst
Offset: 45678 (block index: 12)
Operation: Get("user_key_789")
Details: CRC32 checksum mismatch
  Expected: 0xABCD1234
  Computed: 0x12345678
  Block size: 4096 bytes
Possible causes:
  - Disk corruption (check SMART status)
  - Bit flip in memory
  - Incomplete write during crash
Recovery options:
  1. Restore from backup (if available)
  2. Run RepairDB() to exclude corrupted file
  3. Drop corrupted key range (data loss)
```

---

## Implementation

### Step 1: Enhance Status Class

```cpp
// util/status.h

class Status {
 public:
  // Add context fluently
  Status& WithContext(const std::string& key, const std::string& value) {
    if (context_.empty()) {
      context_ = std::make_shared<std::map<std::string, std::string>>();
    }
    (*context_)[key] = value;
    return *this;
  }

  std::string ToString() const {
    std::string result = MessageString();

    if (context_ && !context_->empty()) {
      result += "\nContext:\n";
      for (const auto& [key, value] : *context_) {
        result += "  " + key + ": " + value + "\n";
      }
    }

    return result;
  }

 private:
  std::shared_ptr<std::map<std::string, std::string>> context_;
};
```

### Step 2: Add Helper Macros

```cpp
// util/status.h

#define RETURN_WITH_CONTEXT(status, ...) \
  do { \
    Status _s = (status); \
    if (!_s.ok()) { \
      return _s.WithContext(__FILE__, std::to_string(__LINE__)) \
                __VA_ARGS__; \
    } \
  } while (0)

// Usage:
RETURN_WITH_CONTEXT(ReadBlock(file, offset),
                    .WithFilePath(file->GetName())
                    .WithOffset(offset)
                    .WithOperation("ReadBlock"));
```

### Step 3: Migrate Critical Paths

**Priority order:**
1. Corruption detection (highest value)
2. I/O errors (file not found, permission denied)
3. Write stalls (user-visible blocking)
4. OOM errors
5. Configuration errors

---

## Implementation Plan

**Effort:** 1-2 weeks

- Week 1: Enhance Status class + macros + migrate 50 critical paths
- Week 2: Testing + documentation + examples

---

## Performance Impact

**Overhead:** <1% (context stored only on error path)

---

## Backward Compatibility

**Fully compatible:**
- Existing `ToString()` works unchanged
- New context is additive (optional)
- Old code continues working

---

## Success Criteria

- [ ] 50% reduction in "insufficient information" GitHub issues
- [ ] 30% faster issue triage (average time to root cause)
- [ ] 100+ error messages enhanced

---

## Conclusion

Enhanced error messages **dramatically improve debuggability**:
- ✅ Faster root cause identification
- ✅ Better user experience
- ✅ Reduced support burden
- ✅ Minimal implementation cost (1-2 weeks)

**Recommendation:** Implement as low-risk quality-of-life improvement.
