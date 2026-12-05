// Copyright 2010-2021, Google Inc.
// All rights reserved.
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are
// met:
//
//     * Redistributions of source code must retain the above copyright
// notice, this list of conditions and the following disclaimer.
//     * Redistributions in binary form must reproduce the above
// copyright notice, this list of conditions and the following disclaimer
// in the documentation and/or other materials provided with the
// distribution.
//     * Neither the name of Google Inc. nor the names of its
// contributors may be used to endorse or promote products derived from
// this software without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
// "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
// LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
// A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
// OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
// SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
// LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
// DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
// THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
// (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
// OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

#include "rewriter/typing_log_writer.h"

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>  // NOLINT
#include <vector>

#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "absl/strings/string_view.h"
#include "absl/synchronization/mutex.h"
#include "absl/synchronization/notification.h"
#include "absl/time/time.h"
#include "base/clock_mock.h"
#include "base/file_util.h"
#include "base/system_util.h"
#include "rewriter/typing_log_crypto.h"
#include "rewriter/typing_log_fake_key_store.h"
#include "rewriter/typing_log_key_chooser.h"
#include "rewriter/typing_log_reader.h"
#include "testing/gmock.h"
#include "testing/gunit.h"
#include "testing/mozctest.h"

namespace mozc {
namespace {

using typing_log::FakeKeys;
using typing_log::FakeKeyStore;
using typing_log::KeyChooser;

// Made-up lines; the secret words must never be on disk as they are.
constexpr absl::string_view kEntry1 =
    "{\"id\":1,\"reading\":\"ひみつのことば\",\"output\":\"秘密の言葉\"}";
constexpr absl::string_view kEntry2 =
    "{\"id\":2,\"reading\":\"あいことば\",\"output\":\"合言葉\"}";
constexpr absl::string_view kOldPlain1 =
    "{\"id\":7,\"reading\":\"ふるいめも\",\"output\":\"古いメモ\"}";
constexpr absl::string_view kOldPlain2 =
    "{\"id\":8,\"reading\":\"きのうのにっき\",\"output\":\"昨日の日記\"}";
constexpr absl::string_view kSecrets[] = {"秘密", "合言葉", "古いメモ",
                                          "日記", "ひみつ", "revert"};

class TypingLogWriterTest : public testing::TestWithTempUserProfile {
 protected:
  TypingLogWriterTest()
      : clock_(absl::FromCivil(absl::CivilSecond(2026, 12, 3, 8, 40, 1),
                               absl::UTCTimeZone())),
        dir_(FileUtil::JoinPath(SystemUtil::GetUserProfileDirectory(),
                                "typing_log")),
        keys_(std::make_shared<FakeKeys>()) {}

  void SetUp() override { MakeWriter(); }

  void MakeWriter() {
    writer_.reset();
    writer_ = std::make_unique<TypingLogWriter>(
        dir_, std::make_unique<FakeKeyStore>(keys_));
  }

  void Enable() {
    ASSERT_OK(FileUtil::CreateDirectory(dir_));
    ASSERT_OK(FileUtil::SetContents(Path("ENABLED"), ""));
  }

  std::string Path(absl::string_view name) const {
    return FileUtil::JoinPath(dir_, name);
  }
  std::string MainLog() const { return Path("typing-2026-12.jsonl"); }
  std::string Raw(const std::string& path) const {
    return FileUtil::GetContents(path).value_or("");
  }

  // Plain lines of one file, with every key the fake store holds.
  std::string Plain(const std::string& path) {
    writer_->Flush();
    FakeKeyStore store(keys_);
    typing_log::LogReader reader(&store);
    std::string out;
    reader.Read(Raw(path), &out);
    EXPECT_TRUE(reader.breaks().empty()) << path;
    return out;
  }

  // The sequence numbers of the records of one file.
  std::vector<uint64_t> Seqs(const std::string& path) {
    writer_->Flush();
    std::vector<uint64_t> seqs;
    for (const absl::string_view line :
         absl::StrSplit(Raw(path), '\n', absl::SkipEmpty())) {
      typing_log::Record record;
      EXPECT_TRUE(typing_log::ParseRecord(line, &record)) << line;
      seqs.push_back(record.seq);
    }
    return seqs;
  }

  // Waits until `n` key store calls are stuck at the gate.
  void WaitAtGate(int n) {
    const absl::Time deadline = absl::Now() + absl::Seconds(10);
    while (absl::Now() < deadline) {
      {
        absl::MutexLock lock(keys_->mutex);
        if (keys_->waiting >= n) {
          return;
        }
      }
      absl::SleepFor(absl::Milliseconds(5));
    }
    FAIL() << "the writer never asked the key store";
  }

  std::vector<std::string> Names() const {
    std::vector<std::string> names;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(dir_, ec)) {
      names.push_back(entry.path().filename().string());
    }
    std::sort(names.begin(), names.end());
    return names;
  }

  // Nothing in the folder holds the made-up text as it is, and every line of
  // every log file is a record.
  void ExpectNothingPlainOnDisk() {
    writer_->Flush();
    for (const std::string& name : Names()) {
      const std::string raw = Raw(Path(name));
      for (const absl::string_view secret : kSecrets) {
        EXPECT_FALSE(absl::StrContains(raw, secret)) << name << ": " << raw;
      }
      if (name == "ENABLED") {
        continue;
      }
      for (const absl::string_view line : absl::StrSplit(raw, '\n')) {
        typing_log::Record record;
        EXPECT_TRUE(line.empty() || typing_log::ParseRecord(line, &record))
            << name << ": " << line;
      }
    }
  }

  static int Mode(const std::string& path) {
    struct stat st;
    return ::stat(path.c_str(), &st) == 0 ? (st.st_mode & 0777) : -1;
  }

  ScopedClockMock clock_;
  const std::string dir_;
  std::shared_ptr<FakeKeys> keys_;
  std::unique_ptr<TypingLogWriter> writer_;
};

TEST_F(TypingLogWriterTest, WritesEncryptedRecordsOnly) {
  Enable();
  EXPECT_TRUE(writer_->AddEntry(1, std::string(kEntry1)));
  EXPECT_TRUE(writer_->AddEntry(2, std::string(kEntry2)));
  writer_->AddRevert(1);
  writer_->Flush();
  ExpectNothingPlainOnDisk();
  ASSERT_EQ(keys_->Ids().size(), 1);
  EXPECT_EQ(Plain(MainLog()),
            absl::StrCat(kEntry1, "\n", kEntry2, "\n{\"revert\":1}\n"));
  // Every record names the key.
  for (const absl::string_view line : absl::StrSplit(Raw(MainLog()), '\n',
                                                     absl::SkipEmpty())) {
    typing_log::Record record;
    ASSERT_TRUE(typing_log::ParseRecord(line, &record));
    EXPECT_EQ(record.key_id, keys_->Ids()[0]);
  }
  EXPECT_EQ(Mode(MainLog()), 0600);
  EXPECT_EQ(Mode(dir_), 0700);
  EXPECT_EQ(writer_->counts().written, 3);
}

TEST_F(TypingLogWriterTest, OffMeansNoFileAndNoKeychain) {
  EXPECT_TRUE(writer_->AddEntry(1, std::string(kEntry1)));
  writer_->Flush();
  EXPECT_FALSE(FileUtil::FileExists(dir_).ok());
  ASSERT_OK(FileUtil::CreateDirectory(dir_));
  EXPECT_TRUE(writer_->AddEntry(1, std::string(kEntry1)));
  writer_->Flush();
  EXPECT_EQ(Names(), std::vector<std::string>{});
  absl::MutexLock lock(keys_->mutex);
  EXPECT_EQ(keys_->calls, 0);
}

TEST_F(TypingLogWriterTest, NoKeyWritesNothingAndCounts) {
  Enable();
  {
    absl::MutexLock lock(keys_->mutex);
    keys_->locked = true;
  }
  EXPECT_TRUE(writer_->AddEntry(1, std::string(kEntry1)));
  writer_->AddRevert(1);
  writer_->Flush();
  EXPECT_EQ(Names(), std::vector<std::string>{"ENABLED"});
  EXPECT_EQ(writer_->counts().no_key, 1);
  EXPECT_EQ(writer_->counts().written, 0);

  // Once unlocked (and after the retry wait), lines are written again; the
  // revert of the dropped entry is not.
  {
    absl::MutexLock lock(keys_->mutex);
    keys_->locked = false;
  }
  clock_->Advance(KeyChooser::kRetryInterval);
  writer_->AddRevert(1);
  EXPECT_TRUE(writer_->AddEntry(2, std::string(kEntry2)));
  EXPECT_EQ(Plain(MainLog()), absl::StrCat(kEntry2, "\n"));
  ExpectNothingPlainOnDisk();
}

TEST_F(TypingLogWriterTest, RevertOnlyForWrittenEntries) {
  Enable();
  writer_->AddRevert(5);  // Never written.
  EXPECT_TRUE(writer_->AddEntry(1, std::string(kEntry1)));
  writer_->AddRevert(1);
  writer_->AddRevert(1);  // Once only.
  EXPECT_EQ(Plain(MainLog()), absl::StrCat(kEntry1, "\n{\"revert\":1}\n"));
}

TEST_F(TypingLogWriterTest, NeverWaitsForTheKeyStore) {
  Enable();
  absl::Notification gate;
  keys_->gate = &gate;
  // The writer thread is stuck in the key store; the typing path is not.
  const absl::Time start = absl::Now();
  for (uint64_t id = 1; id <= TypingLogWriter::kMaxQueue + 1; ++id) {
    writer_->AddEntry(id, std::string(kEntry1));
  }
  EXPECT_FALSE(writer_->AddEntry(9999, std::string(kEntry1)));
  EXPECT_LT(absl::Now() - start, absl::Seconds(2));
  const uint64_t full = writer_->counts().queue_full;
  EXPECT_GE(full, 1);
  gate.Notify();
  writer_->Flush();
  keys_->gate = nullptr;
  // One line is with the writer, the queue holds the rest.
  EXPECT_EQ(writer_->counts().written + full, TypingLogWriter::kMaxQueue + 2);
  EXPECT_GE(writer_->counts().written, TypingLogWriter::kMaxQueue);
  ExpectNothingPlainOnDisk();
}

TEST_F(TypingLogWriterTest, WritesQueuedLinesWhenDestroyed) {
  Enable();
  EXPECT_TRUE(writer_->AddEntry(1, std::string(kEntry1)));
  writer_.reset();
  MakeWriter();
  EXPECT_EQ(Plain(MainLog()), absl::StrCat(kEntry1, "\n"));
}

// The log written before encryption is converted at the first write with a
// key: every month, written again in full, then renamed over the old file.
TEST_F(TypingLogWriterTest, ConvertsPlainFiles) {
  Enable();
  const std::string november = Path("typing-2026-11.jsonl");
  ASSERT_OK(FileUtil::SetContents(
      MainLog(), absl::StrCat(kOldPlain1, "\n{\"revert\":7}\n", kOldPlain2,
                              "\n")));
  ASSERT_OK(FileUtil::SetContents(november, absl::StrCat(kOldPlain2, "\n")));
  ASSERT_EQ(::chmod(MainLog().c_str(), 0644), 0);
  struct stat before;
  ASSERT_EQ(::stat(MainLog().c_str(), &before), 0);

  EXPECT_TRUE(writer_->AddEntry(1, std::string(kEntry1)));
  writer_->Flush();
  ExpectNothingPlainOnDisk();
  EXPECT_EQ(Plain(MainLog()),
            absl::StrCat(kOldPlain1, "\n{\"revert\":7}\n", kOldPlain2, "\n",
                         kEntry1, "\n"));
  EXPECT_EQ(Plain(november), absl::StrCat(kOldPlain2, "\n"));
  EXPECT_EQ(writer_->counts().converted, 4);
  EXPECT_EQ(Seqs(MainLog()), (std::vector<uint64_t>{1, 2, 3, 4}));
  // A new file took the old one's place; no temporary file is left.
  struct stat after;
  ASSERT_EQ(::stat(MainLog().c_str(), &after), 0);
  EXPECT_NE(after.st_ino, before.st_ino);
  EXPECT_EQ(Mode(MainLog()), 0600);
  EXPECT_EQ(Mode(november), 0600);
  EXPECT_EQ(Names(), (std::vector<std::string>{
                         "ENABLED", "typing-2026-11.jsonl",
                         "typing-2026-12.jsonl"}));
}

// The rename that ends a conversion fails (a folder sits where the temporary
// file goes), as when the process stops right after the plain lines were
// moved to the new key's file. Every later write tries again; the moved lines
// are never added a second time.
TEST_F(TypingLogWriterTest, ConversionThatStoppedHalfWayAddsNoSecondCopy) {
  Enable();
  std::string record;
  ASSERT_TRUE(typing_log::EncryptLine(std::string(32, 'o'), kEntry1, 1,
                                      &record));
  ASSERT_OK(FileUtil::SetContents(
      MainLog(), absl::StrCat(record, "\n", kOldPlain1, "\n", kOldPlain2,
                              "\n")));
  const std::string blocker = Path("typing-2026-12.jsonl.new");
  ASSERT_OK(FileUtil::CreateDirectory(blocker));
  EXPECT_TRUE(writer_->AddEntry(2, std::string(kEntry2)));
  EXPECT_TRUE(writer_->AddEntry(3, std::string(kEntry2)));
  writer_->Flush();
  ASSERT_EQ(keys_->Ids().size(), 1);
  const std::string new_log =
      Path(absl::StrCat("typing-2026-12-k", keys_->Ids()[0], ".jsonl"));
  EXPECT_EQ(Plain(new_log), absl::StrCat(kOldPlain1, "\n", kOldPlain2, "\n",
                                         kEntry2, "\n", kEntry2, "\n"));

  // A new process, and the rename works again.
  ASSERT_OK(FileUtil::RemoveDirectory(blocker));
  MakeWriter();
  EXPECT_TRUE(writer_->AddEntry(4, std::string(kEntry1)));
  writer_->Flush();
  EXPECT_EQ(Raw(MainLog()), absl::StrCat(record, "\n"));
  EXPECT_EQ(Plain(new_log),
            absl::StrCat(kOldPlain1, "\n", kOldPlain2, "\n", kEntry2, "\n",
                         kEntry2, "\n", kEntry1, "\n"));
  EXPECT_EQ(Seqs(new_log), (std::vector<uint64_t>{1, 2, 3, 4, 5}));
  ExpectNothingPlainOnDisk();
}

// A record whose number is out of range holds no plain text: conversion keeps
// it as it is instead of encrypting it as a plain line.
TEST_F(TypingLogWriterTest, ConversionKeepsRecordsWithAnOutOfRangeNumber) {
  Enable();
  std::string record;
  ASSERT_TRUE(typing_log::EncryptLine(std::string(32, 'o'), kEntry1, 1,
                                      &record));
  std::string zero = record;
  const size_t at = zero.find("\"seq\":1,");
  ASSERT_NE(at, std::string::npos);
  zero.replace(at, 8, "\"seq\":0,");
  ASSERT_TRUE(typing_log::LooksLikeRecord(zero));
  // A file of this writer's own key (none yet: the first one) and a file of
  // another key.
  ASSERT_OK(FileUtil::SetContents(
      Path("typing-2026-11.jsonl"),
      absl::StrCat(kOldPlain1, "\n", zero, "\n")));
  ASSERT_OK(FileUtil::SetContents(
      MainLog(), absl::StrCat(record, "\n", zero, "\n", kOldPlain2, "\n")));
  EXPECT_TRUE(writer_->AddEntry(1, std::string(kEntry2)));
  writer_->Flush();
  const std::vector<std::string> november =
      absl::StrSplit(Raw(Path("typing-2026-11.jsonl")), '\n', absl::SkipEmpty());
  ASSERT_EQ(november.size(), 2);
  EXPECT_EQ(november[1], zero);
  EXPECT_EQ(Raw(MainLog()), absl::StrCat(record, "\n", zero, "\n"));
  const std::string new_log =
      Path(absl::StrCat("typing-2026-12-k", keys_->Ids()[0], ".jsonl"));
  EXPECT_EQ(Plain(new_log), absl::StrCat(kOldPlain2, "\n", kEntry2, "\n"));
  EXPECT_EQ(writer_->counts().converted, 2);
  for (const std::string& name : Names()) {
    const std::string raw = Raw(Path(name));
    for (const absl::string_view secret : kSecrets) {
      EXPECT_FALSE(absl::StrContains(raw, secret)) << name;
    }
  }
}

TEST_F(TypingLogWriterTest, RecordsAreNumberedInEachFile) {
  Enable();
  EXPECT_TRUE(writer_->AddEntry(1, std::string(kEntry1)));
  EXPECT_TRUE(writer_->AddEntry(2, std::string(kEntry2)));
  writer_->AddRevert(1);
  EXPECT_EQ(Seqs(MainLog()), (std::vector<uint64_t>{1, 2, 3}));
  MakeWriter();  // A new process carries on.
  EXPECT_TRUE(writer_->AddEntry(3, std::string(kEntry1)));
  EXPECT_EQ(Seqs(MainLog()), (std::vector<uint64_t>{1, 2, 3, 4}));
  clock_->Advance(absl::Hours(24 * 31));
  EXPECT_TRUE(writer_->AddEntry(4, std::string(kEntry2)));
  EXPECT_EQ(Seqs(Path("typing-2027-01.jsonl")), (std::vector<uint64_t>{1}));
}

TEST_F(TypingLogWriterTest, ConvertsDamagedPlainLinesToo) {
  Enable();
  // A plain line cut short, and no line break at the end.
  ASSERT_OK(FileUtil::SetContents(
      MainLog(), absl::StrCat(kOldPlain1, "\n", kOldPlain2.substr(0, 20))));
  EXPECT_TRUE(writer_->AddEntry(1, std::string(kEntry1)));
  ExpectNothingPlainOnDisk();
  EXPECT_EQ(Plain(MainLog()),
            absl::StrCat(kOldPlain1, "\n", kOldPlain2.substr(0, 20), "\n",
                         kEntry1, "\n"));
}

TEST_F(TypingLogWriterTest, RemovesALeftOverTemporaryFile) {
  Enable();
  ASSERT_OK(FileUtil::SetContents(Path("typing-2026-12.jsonl.new"), "x\n"));
  ASSERT_OK(FileUtil::SetContents(MainLog(), absl::StrCat(kOldPlain1, "\n")));
  EXPECT_TRUE(writer_->AddEntry(1, std::string(kEntry1)));
  ExpectNothingPlainOnDisk();
  EXPECT_EQ(Names(), (std::vector<std::string>{"ENABLED",
                                               "typing-2026-12.jsonl"}));
}

TEST_F(TypingLogWriterTest, ConvertsNothingWhileOff) {
  ASSERT_OK(FileUtil::CreateDirectory(dir_));
  ASSERT_OK(FileUtil::SetContents(MainLog(), absl::StrCat(kOldPlain1, "\n")));
  EXPECT_TRUE(writer_->AddEntry(1, std::string(kEntry1)));
  writer_->Flush();
  EXPECT_EQ(Raw(MainLog()), absl::StrCat(kOldPlain1, "\n"));
}

TEST_F(TypingLogWriterTest, NoConversionWithoutAKey) {
  Enable();
  ASSERT_OK(FileUtil::SetContents(MainLog(), absl::StrCat(kOldPlain1, "\n")));
  {
    absl::MutexLock lock(keys_->mutex);
    keys_->fail_add = true;
  }
  EXPECT_TRUE(writer_->AddEntry(1, std::string(kEntry1)));
  writer_->Flush();
  // Left as it was; nothing new and plain is added.
  EXPECT_EQ(Raw(MainLog()), absl::StrCat(kOldPlain1, "\n"));
  EXPECT_EQ(writer_->counts().no_key, 1);
}

TEST_F(TypingLogWriterTest, LinkedFilesAreNeitherConvertedNorWritten) {
  Enable();
  const std::string target =
      FileUtil::JoinPath(SystemUtil::GetUserProfileDirectory(), "elsewhere");
  ASSERT_OK(FileUtil::SetContents(target, absl::StrCat(kOldPlain1, "\n")));
  ASSERT_EQ(::symlink(target.c_str(), MainLog().c_str()), 0);
  EXPECT_TRUE(writer_->AddEntry(1, std::string(kEntry1)));
  writer_->Flush();
  EXPECT_EQ(Raw(target), absl::StrCat(kOldPlain1, "\n"));
  EXPECT_EQ(writer_->counts().written, 0);

  ASSERT_OK(FileUtil::Unlink(MainLog()));
  ASSERT_EQ(::link(target.c_str(), MainLog().c_str()), 0);
  EXPECT_TRUE(writer_->AddEntry(1, std::string(kEntry1)));
  writer_->Flush();
  EXPECT_EQ(Raw(target), absl::StrCat(kOldPlain1, "\n"));
  EXPECT_EQ(writer_->counts().written, 0);
}

// The key was deleted: a new key, and a new file for it. The old file is not
// touched.
TEST_F(TypingLogWriterTest, NewKeyGetsANewFile) {
  Enable();
  EXPECT_TRUE(writer_->AddEntry(1, std::string(kEntry1)));
  writer_->Flush();
  const std::string old_id = keys_->Ids()[0];
  const std::string old_key = keys_->KeyOf(old_id);
  const std::string old_raw = Raw(MainLog());
  keys_->Remove(old_id);
  clock_->Advance(KeyChooser::kRecheckInterval);

  EXPECT_TRUE(writer_->AddEntry(2, std::string(kEntry2)));
  writer_->AddRevert(1);
  writer_->Flush();
  ASSERT_EQ(keys_->Ids().size(), 1);
  const std::string new_id = keys_->Ids()[0];
  EXPECT_NE(new_id, old_id);
  EXPECT_EQ(Raw(MainLog()), old_raw);
  const std::string new_log = Path(absl::StrCat("typing-2026-12-k", new_id,
                                                ".jsonl"));
  EXPECT_EQ(Plain(new_log), absl::StrCat(kEntry2, "\n{\"revert\":1}\n"));
  ExpectNothingPlainOnDisk();
  // The old lines can still be read with the old key.
  keys_->AddKey(old_key);
  EXPECT_EQ(Plain(MainLog()), absl::StrCat(kEntry1, "\n"));
}

// After an update the converter may not read its old key without asking.
// The same as above, in a new process.
TEST_F(TypingLogWriterTest, UnreadableOldKeyAfterAnUpdate) {
  Enable();
  const std::string old_id = keys_->AddKey(std::string(32, 'o'));
  std::string record;
  ASSERT_TRUE(typing_log::EncryptLine(std::string(32, 'o'), kEntry1, 1, &record));
  const std::string old_raw = absl::StrCat(record, "\n");
  ASSERT_OK(FileUtil::SetContents(MainLog(), old_raw));
  {
    absl::MutexLock lock(keys_->mutex);
    keys_->denied.insert(old_id);
  }
  EXPECT_TRUE(writer_->AddEntry(2, std::string(kEntry2)));
  writer_->Flush();
  EXPECT_EQ(Raw(MainLog()), old_raw);
  ASSERT_EQ(keys_->Ids().size(), 2);
  const std::string new_id = keys_->Ids()[1];
  {
    absl::MutexLock lock(keys_->mutex);
    keys_->denied.clear();
  }
  EXPECT_EQ(Plain(Path(absl::StrCat("typing-2026-12-k", new_id, ".jsonl"))),
            absl::StrCat(kEntry2, "\n"));
}

// An older version wrote plain lines into a file of a key that is gone: the
// file keeps its records as they are, its plain lines move to the new key's
// file, encrypted.
TEST_F(TypingLogWriterTest, PlainLinesInAFileOfAnotherKey) {
  Enable();
  std::string record;
  ASSERT_TRUE(typing_log::EncryptLine(std::string(32, 'o'), kEntry1, 1, &record));
  ASSERT_OK(FileUtil::SetContents(
      MainLog(), absl::StrCat(record, "\n", kOldPlain1, "\n")));
  EXPECT_TRUE(writer_->AddEntry(2, std::string(kEntry2)));
  writer_->Flush();
  ExpectNothingPlainOnDisk();
  EXPECT_EQ(Raw(MainLog()), absl::StrCat(record, "\n"));
  const std::string new_id = keys_->Ids()[0];
  EXPECT_EQ(Plain(Path(absl::StrCat("typing-2026-12-k", new_id, ".jsonl"))),
            absl::StrCat(kOldPlain1, "\n", kEntry2, "\n"));
}

TEST_F(TypingLogWriterTest, ACutLineLosesOnlyItself) {
  Enable();
  EXPECT_TRUE(writer_->AddEntry(1, std::string(kEntry1)));
  writer_->Flush();
  // Power lost in the middle of the next append.
  std::string raw = Raw(MainLog());
  std::string second;
  ASSERT_TRUE(typing_log::EncryptLine(keys_->KeyOf(keys_->Ids()[0]), kEntry2,
                                      2, &second));
  ASSERT_OK(FileUtil::SetContents(
      MainLog(), absl::StrCat(raw, second.substr(0, second.size() / 2))));
  MakeWriter();  // A new process.
  EXPECT_TRUE(writer_->AddEntry(3, std::string(kEntry2)));
  writer_->Flush();
  // The cut record is not a record any more and is treated as plain text:
  // it is kept, encrypted again, and reads back as a damaged line.
  ExpectNothingPlainOnDisk();
  const std::string plain = Plain(MainLog());
  EXPECT_TRUE(absl::StartsWith(plain, absl::StrCat(kEntry1, "\n"))) << plain;
  EXPECT_TRUE(absl::EndsWith(plain, absl::StrCat("\n", kEntry2, "\n")))
      << plain;
}

TEST_F(TypingLogWriterTest, OneFilePerMonth) {
  Enable();
  EXPECT_TRUE(writer_->AddEntry(1, std::string(kEntry1)));
  writer_->Flush();
  clock_->Advance(absl::Hours(24 * 31));
  EXPECT_TRUE(writer_->AddEntry(2, std::string(kEntry2)));
  EXPECT_EQ(Plain(Path("typing-2027-01.jsonl")), absl::StrCat(kEntry2, "\n"));
  EXPECT_EQ(Plain(MainLog()), absl::StrCat(kEntry1, "\n"));
}

TEST_F(TypingLogWriterTest, ClearDeletesLogsAndQueuedLines) {
  Enable();
  EXPECT_TRUE(writer_->AddEntry(1, std::string(kEntry1)));
  writer_->Flush();
  ASSERT_OK(FileUtil::SetContents(Path("typing-2026-11-kabc.jsonl"), "x\n"));
  ASSERT_OK(FileUtil::SetContents(Path("typing-2026-12.jsonl.new"), "x\n"));
  ASSERT_OK(FileUtil::SetContents(Path("notes.txt"), "kept\n"));

  // Queued just before the clear: dropped, or written and then deleted.
  EXPECT_TRUE(writer_->AddEntry(2, std::string(kEntry2)));
  writer_->Clear();
  writer_->Flush();
  EXPECT_EQ(Names(), (std::vector<std::string>{"ENABLED", "notes.txt"}));
  // Revert of an entry from before the clear: nothing.
  writer_->AddRevert(1);
  writer_->Flush();
  EXPECT_EQ(Names(), (std::vector<std::string>{"ENABLED", "notes.txt"}));
}

// "Clear history" while the writer thread is stuck in a keychain call: the
// clear does not wait for it, and the line queued before it is not written.
TEST_F(TypingLogWriterTest, ClearDoesNotWaitForTheKeychain) {
  Enable();
  ASSERT_OK(FileUtil::SetContents(MainLog(), absl::StrCat(kOldPlain1, "\n")));
  absl::Notification gate;
  keys_->gate = &gate;
  EXPECT_TRUE(writer_->AddEntry(1, std::string(kEntry1)));
  WaitAtGate(1);
  absl::Notification cleared;
  std::thread clear([this, &cleared] {
    writer_->Clear();
    cleared.Notify();
  });
  EXPECT_TRUE(cleared.WaitForNotificationWithTimeout(absl::Seconds(5)));
  EXPECT_EQ(Names(), std::vector<std::string>{"ENABLED"});
  gate.Notify();
  clear.join();
  writer_->Flush();
  keys_->gate = nullptr;
  EXPECT_EQ(Names(), std::vector<std::string>{"ENABLED"});
  EXPECT_EQ(writer_->counts().written, 0);
}

// Shutdown while the writer thread is stuck in a keychain call: the
// destructor returns after kStopWait, the queued lines are dropped, and the
// thread writes nothing when the call returns.
TEST_F(TypingLogWriterTest, ShutdownDoesNotWaitForTheKeychain) {
  Enable();
  absl::Notification gate;
  keys_->gate = &gate;
  EXPECT_TRUE(writer_->AddEntry(1, std::string(kEntry1)));
  EXPECT_TRUE(writer_->AddEntry(2, std::string(kEntry2)));
  WaitAtGate(1);
  absl::Notification destroyed;
  const absl::Time start = absl::Now();
  std::thread stop([this, &destroyed] {
    writer_.reset();
    destroyed.Notify();
  });
  EXPECT_TRUE(destroyed.WaitForNotificationWithTimeout(
      TypingLogWriter::kStopWait + absl::Seconds(5)));
  EXPECT_GE(absl::Now() - start, TypingLogWriter::kStopWait);
  gate.Notify();
  stop.join();
  // The thread ends by itself and lets go of the key store.
  const absl::Time deadline = absl::Now() + absl::Seconds(10);
  while (keys_.use_count() > 1 && absl::Now() < deadline) {
    absl::SleepFor(absl::Milliseconds(5));
  }
  EXPECT_EQ(keys_.use_count(), 1);
  keys_->gate = nullptr;
  EXPECT_EQ(Names(), std::vector<std::string>{"ENABLED"});
  MakeWriter();
}

}  // namespace
}  // namespace mozc
