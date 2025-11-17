//  Copyright (c) 2011-present, Facebook, Inc.  All rights reserved.
//  This source code is licensed under both the GPLv2 (found in the
//  COPYING file in the root directory) and Apache 2.0 License
//  (found in the LICENSE.Apache file in the root directory).

#include "rocksdb/status.h"

#include "test_util/testharness.h"

namespace ROCKSDB_NAMESPACE {

class StatusTest : public testing::Test {};

TEST_F(StatusTest, Basic) {
  Status s = Status::OK();
  ASSERT_TRUE(s.ok());
  ASSERT_EQ("OK", s.ToString());

  s = Status::NotFound("key not found");
  ASSERT_FALSE(s.ok());
  ASSERT_TRUE(s.IsNotFound());
  ASSERT_EQ("NotFound: key not found", s.ToString());
}

TEST_F(StatusTest, WithContext) {
  Status s = Status::Corruption("checksum mismatch");
  ASSERT_FALSE(s.ok());
  ASSERT_TRUE(s.IsCorruption());

  // Add context
  s.WithFilePath("/data/test.sst")
   .WithOffset(12345)
   .WithOperation("ReadBlock");

  std::string str = s.ToString();
  ASSERT_TRUE(str.find("Corruption: checksum mismatch") != std::string::npos);
  ASSERT_TRUE(str.find("File path: /data/test.sst") != std::string::npos);
  ASSERT_TRUE(str.find("Offset: 12345") != std::string::npos);
  ASSERT_TRUE(str.find("Operation: ReadBlock") != std::string::npos);
}

TEST_F(StatusTest, WithDetails) {
  Status s = Status::Corruption("block checksum mismatch");
  s.WithDetails("Expected: 0xABCD, Got: 0x1234")
   .WithFilePath("/data/file.sst");

  std::string str = s.ToString();
  ASSERT_TRUE(str.find("Details: Expected: 0xABCD, Got: 0x1234") != std::string::npos);
  ASSERT_TRUE(str.find("File path: /data/file.sst") != std::string::npos);
}

TEST_F(StatusTest, WithRecoveryHint) {
  Status s = Status::IOError("file not found");
  s.WithFilePath("/missing/file.sst")
   .WithRecoveryHint("Restore from backup or run RepairDB()");

  std::string str = s.ToString();
  ASSERT_TRUE(str.find("Recovery hint: Restore from backup") != std::string::npos);
}

TEST_F(StatusTest, GetContext) {
  Status s = Status::IOError("cannot open file");
  s.WithFilePath("/data/test.sst")
   .WithOperation("Open")
   .WithContext("errno", "2");

  ASSERT_EQ("/data/test.sst", s.GetContext("file_path"));
  ASSERT_EQ("Open", s.GetContext("operation"));
  ASSERT_EQ("2", s.GetContext("errno"));
  ASSERT_EQ("", s.GetContext("nonexistent"));
}

TEST_F(StatusTest, HasContext) {
  Status s1 = Status::OK();
  ASSERT_FALSE(s1.HasContext());

  Status s2 = Status::IOError("error");
  ASSERT_FALSE(s2.HasContext());

  s2.WithFilePath("/test");
  ASSERT_TRUE(s2.HasContext());
}

TEST_F(StatusTest, CopyPreservesContext) {
  Status s1 = Status::Corruption("data corrupted");
  s1.WithFilePath("/data/test.sst")
    .WithOffset(999)
    .WithOperation("Read");

  // Copy constructor
  Status s2 = s1;
  ASSERT_EQ(s1.GetContext("file_path"), s2.GetContext("file_path"));
  ASSERT_EQ(s1.GetContext("offset"), s2.GetContext("offset"));
  ASSERT_EQ(s1.GetContext("operation"), s2.GetContext("operation"));

  // Copy assignment
  Status s3;
  s3 = s1;
  ASSERT_EQ(s1.GetContext("file_path"), s3.GetContext("file_path"));
  ASSERT_EQ(s1.GetContext("offset"), s3.GetContext("offset"));
}

TEST_F(StatusTest, MovePreservesContext) {
  Status s1 = Status::IOError("io error");
  s1.WithFilePath("/data/test.sst")
    .WithOperation("Write");

  // Move constructor
  Status s2 = std::move(s1);
  ASSERT_EQ("/data/test.sst", s2.GetContext("file_path"));
  ASSERT_EQ("Write", s2.GetContext("operation"));

  // Move assignment
  Status s3 = Status::Corruption("corrupt");
  s3.WithFilePath("/other/file.sst");

  Status s4;
  s4 = std::move(s3);
  ASSERT_EQ("/other/file.sst", s4.GetContext("file_path"));
}

TEST_F(StatusTest, ChainedContextCalls) {
  Status s = Status::Corruption("checksum mismatch");
  s.WithFilePath("/data/test.sst")
   .WithOffset(12345)
   .WithOperation("ReadBlock")
   .WithDetails("CRC32 mismatch: expected=0xABCD, got=0x1234")
   .WithRecoveryHint("Run RepairDB() or restore from backup");

  std::string str = s.ToString();
  ASSERT_TRUE(str.find("Corruption: checksum mismatch") != std::string::npos);
  ASSERT_TRUE(str.find("Operation: ReadBlock") != std::string::npos);
  ASSERT_TRUE(str.find("File path: /data/test.sst") != std::string::npos);
  ASSERT_TRUE(str.find("Offset: 12345") != std::string::npos);
  ASSERT_TRUE(str.find("Details: CRC32 mismatch") != std::string::npos);
  ASSERT_TRUE(str.find("Recovery hint: Run RepairDB()") != std::string::npos);
}

TEST_F(StatusTest, ContextOrderInToString) {
  Status s = Status::IOError("read failed");
  s.WithRecoveryHint("Check disk health")
   .WithDetails("Timeout after 30s")
   .WithOffset(500)
   .WithFilePath("/data/file.sst")
   .WithOperation("Read");

  std::string str = s.ToString();

  // Verify preferred order: operation, file_path, offset, details, recovery_hint
  size_t op_pos = str.find("Operation:");
  size_t file_pos = str.find("File path:");
  size_t offset_pos = str.find("Offset:");
  size_t details_pos = str.find("Details:");
  size_t recovery_pos = str.find("Recovery hint:");

  ASSERT_NE(std::string::npos, op_pos);
  ASSERT_NE(std::string::npos, file_pos);
  ASSERT_NE(std::string::npos, offset_pos);
  ASSERT_NE(std::string::npos, details_pos);
  ASSERT_NE(std::string::npos, recovery_pos);

  // Check order
  ASSERT_LT(op_pos, file_pos);
  ASSERT_LT(file_pos, offset_pos);
  ASSERT_LT(offset_pos, details_pos);
  ASSERT_LT(details_pos, recovery_pos);
}

TEST_F(StatusTest, CustomContextKeys) {
  Status s = Status::InvalidArgument("bad parameter");
  s.WithContext("parameter_name", "max_open_files")
   .WithContext("parameter_value", "-1")
   .WithContext("valid_range", "1-10000");

  ASSERT_EQ("max_open_files", s.GetContext("parameter_name"));
  ASSERT_EQ("-1", s.GetContext("parameter_value"));
  ASSERT_EQ("1-10000", s.GetContext("valid_range"));

  std::string str = s.ToString();
  ASSERT_TRUE(str.find("Parameter name: max_open_files") != std::string::npos);
  ASSERT_TRUE(str.find("Parameter value: -1") != std::string::npos);
}

TEST_F(StatusTest, OKStatusNoContext) {
  Status s = Status::OK();
  s.WithFilePath("/test");  // Should not crash on OK status
  ASSERT_EQ("OK", s.ToString());
  ASSERT_TRUE(s.ok());
}

TEST_F(StatusTest, EmptyContext) {
  Status s = Status::NotFound("key missing");
  ASSERT_FALSE(s.HasContext());
  ASSERT_EQ("", s.GetContext("file_path"));

  std::string str = s.ToString();
  ASSERT_EQ("NotFound: key missing", str);
}

TEST_F(StatusTest, CorruptionWithContext) {
  // Simulate real-world corruption error
  Status s = Status::Corruption("Block checksum mismatch");
  s.WithFilePath("/data/rocksdb/000123.sst")
   .WithOffset(45678)
   .WithOperation("Get(\"user_key_123\")")
   .WithDetails("Checksum mismatch (type=1): expected=2882343476, computed=305441144, block_size=4096")
   .WithRecoveryHint("Possible causes: disk corruption (check SMART status), bit flip in memory, or incomplete write during crash. Recovery: restore from backup or run RepairDB()");

  std::string str = s.ToString();
  ASSERT_TRUE(str.find("Corruption: Block checksum mismatch") != std::string::npos);
  ASSERT_TRUE(str.find("000123.sst") != std::string::npos);
  ASSERT_TRUE(str.find("45678") != std::string::npos);
  ASSERT_TRUE(str.find("user_key_123") != std::string::npos);
}

TEST_F(StatusTest, IOErrorWithContext) {
  // Simulate real-world I/O error
  Status s = Status::PathNotFound("File not found");
  s.WithFilePath("/data/rocksdb/000123.sst")
   .WithOperation("Opening SST file for read")
   .WithDetails("File or directory does not exist")
   .WithRecoveryHint("Verify the path exists. File may have been deleted by external process or the path is incorrect");

  std::string str = s.ToString();
  ASSERT_TRUE(s.IsPathNotFound());
  ASSERT_TRUE(str.find("000123.sst") != std::string::npos);
}

TEST_F(StatusTest, IncompleteWithContext) {
  // Simulate write stall
  Status s = Status::Incomplete("Write stall triggered");
  s.WithOperation("Write")
   .WithDetails("Compaction cannot keep up with write rate")
   .WithContext("delay_microseconds", "5000")
   .WithRecoveryHint("Wait for compaction to complete or increase max_background_jobs/max_background_compactions");

  std::string str = s.ToString();
  ASSERT_TRUE(s.IsIncomplete());
  ASSERT_TRUE(str.find("Write stall") != std::string::npos);
  ASSERT_TRUE(str.find("delay_microseconds") != std::string::npos);
}

}  // namespace ROCKSDB_NAMESPACE

int main(int argc, char** argv) {
  ROCKSDB_NAMESPACE::port::InstallStackTraceHandler();
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
