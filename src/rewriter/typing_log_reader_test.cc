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

#include "rewriter/typing_log_reader.h"

#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "absl/strings/escaping.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "base/file_util.h"
#include "base/system_util.h"
#include "rewriter/typing_log_crypto.h"
#include "rewriter/typing_log_fake_key_store.h"
#include "testing/gmock.h"
#include "testing/gunit.h"
#include "testing/mozctest.h"

namespace mozc {
namespace typing_log {
namespace {

constexpr absl::string_view kEntry =
    "{\"id\":1,\"reading\":\"ひみつ\",\"output\":\"秘密\"}";
constexpr absl::string_view kPlain =
    "{\"id\":2,\"reading\":\"まえの\",\"output\":\"前の\"}";

class TypingLogReaderTest : public testing::TestWithTempUserProfile {
 protected:
  TypingLogReaderTest() : keys_(std::make_shared<FakeKeys>()) {
    key_ = std::string(32, 'a');
    id_ = keys_->AddKey(key_);
  }

  std::string Encrypt(absl::string_view line, absl::string_view key,
                      uint64_t seq = 1) {
    std::string record;
    EXPECT_TRUE(EncryptLine(key, line, seq, &record));
    return record;
  }

  std::string WriteFile(absl::string_view name, absl::string_view content) {
    const std::string path =
        FileUtil::JoinPath(SystemUtil::GetUserProfileDirectory(), name);
    EXPECT_OK(FileUtil::SetContents(path, content));
    return path;
  }

  int Run(const std::vector<std::string>& args, std::string* out,
          std::string* err) {
    std::ostringstream out_stream, err_stream;
    const int rc = ReaderMain(
        args,
        [this](const std::string& keychain) -> std::unique_ptr<KeyStore> {
          keychain_arg_ = keychain;
          return std::make_unique<FakeKeyStore>(keys_);
        },
        out_stream, err_stream);
    *out = out_stream.str();
    *err = err_stream.str();
    return rc;
  }

  std::shared_ptr<FakeKeys> keys_;
  std::string key_, id_, keychain_arg_;
};

TEST_F(TypingLogReaderTest, DecryptsRecordsAndPassesPlainLines) {
  const std::string other_key(32, 'b');
  // One bit of the ciphertext changed, in a record of the right form.
  Record record;
  ASSERT_TRUE(ParseRecord(Encrypt(kEntry, key_), &record));
  record.data[20] ^= 1;
  const std::string damaged =
      absl::StrCat("{\"enc\":1,\"key\":\"", record.key_id,
                   "\",\"seq\":1,\"data\":\"",
                   absl::Base64Escape(record.data), "\"}");
  const std::string content = absl::StrCat(
      Encrypt(kEntry, key_), "\n", kPlain, "\n", damaged, "\n",
      Encrypt(kEntry, other_key), "\n", Encrypt("{\"revert\":1}", key_, 2),
      "\n\n");
  FakeKeyStore store(keys_);
  LogReader reader(&store);
  std::string out;
  reader.Read(content, &out);
  EXPECT_EQ(out, absl::StrCat(kEntry, "\n", kPlain, "\n{\"revert\":1}\n"));
  EXPECT_EQ(reader.counts().decrypted, 2);
  EXPECT_EQ(reader.counts().plain, 1);
  EXPECT_EQ(reader.counts().damaged, 1);
  EXPECT_EQ(reader.counts().no_key.at(KeyId(other_key)), 1);
  EXPECT_TRUE(reader.breaks().empty());
  // One keychain read per key id.
  absl::MutexLock lock(keys_->mutex);
  EXPECT_EQ(keys_->reads, 2);
}

// Whole lines removed, repeated or moved: each record is fine on its own,
// the numbers tell. A repeated record is left out.
TEST_F(TypingLogReaderTest, FindsMissingRepeatedAndMovedLines) {
  const std::string one = Encrypt("{\"id\":1}", key_, 1);
  const std::string two = Encrypt("{\"id\":2}", key_, 2);
  const std::string three = Encrypt("{\"id\":3}", key_, 3);
  const std::string four = Encrypt("{\"id\":4}", key_, 4);
  const std::string five = Encrypt("{\"id\":5}", key_, 5);
  FakeKeyStore store(keys_);
  LogReader reader(&store);
  std::string out;
  // 2 removed, 1 repeated, 5 before 4.
  reader.Read(absl::StrCat(one, "\n", three, "\n", one, "\n", five, "\n",
                           four, "\n"),
              &out);
  EXPECT_EQ(out, "{\"id\":1}\n{\"id\":3}\n{\"id\":5}\n{\"id\":4}\n");
  ASSERT_EQ(reader.breaks().size(), 4);
  EXPECT_EQ(reader.breaks()[0].kind, LogReader::SequenceBreak::kMissing);
  EXPECT_EQ(reader.breaks()[0].line, 2);
  EXPECT_EQ(reader.breaks()[0].expected, 2);
  EXPECT_EQ(reader.breaks()[0].found, 3);
  EXPECT_EQ(reader.breaks()[1].kind, LogReader::SequenceBreak::kRepeated);
  EXPECT_EQ(reader.breaks()[1].line, 3);
  EXPECT_EQ(reader.breaks()[2].kind, LogReader::SequenceBreak::kMissing);
  EXPECT_EQ(reader.breaks()[3].kind, LogReader::SequenceBreak::kOutOfOrder);
  EXPECT_EQ(reader.counts().repeated, 1);
  EXPECT_EQ(reader.counts().decrypted, 4);

  // Each file counts on its own; numbers that run on give no warning.
  reader.Read(absl::StrCat(one, "\n", two, "\n"), &out);
  EXPECT_TRUE(reader.breaks().empty());

  // The tool warns and still exits 0.
  const std::string path = WriteFile(
      "typing-2026-12.jsonl", absl::StrCat(one, "\n", three, "\n", three, "\n"));
  std::string err;
  EXPECT_EQ(Run({path}, &out, &err), kReaderOk);
  EXPECT_EQ(out, "{\"id\":1}\n{\"id\":3}\n");
  EXPECT_TRUE(absl::StrContains(err, "lines 2 to 2 are missing")) << err;
  EXPECT_TRUE(absl::StrContains(err, "repeated line left out")) << err;
  EXPECT_TRUE(absl::StrContains(err, "1 repeated, 2 sequence warnings")) << err;
}

// Records with a number the writer never makes (0, a leading zero, more than
// 20 digits, above 2^64-1) count as damaged and are not printed.
TEST_F(TypingLogReaderTest, OutOfRangeNumbersAreDamaged) {
  const std::string good = Encrypt(kEntry, key_, 1);
  Record record;
  ASSERT_TRUE(ParseRecord(good, &record));
  std::string content = absl::StrCat(good, "\n");
  for (const absl::string_view seq :
       {"0", "02", "000000000000000000003", "18446744073709551616"}) {
    absl::StrAppend(&content, "{\"enc\":1,\"key\":\"", record.key_id,
                    "\",\"seq\":", seq, ",\"data\":\"",
                    absl::Base64Escape(record.data), "\"}\n");
  }
  const std::string path = WriteFile("typing-2026-12.jsonl", content);
  std::string out, err;
  EXPECT_EQ(Run({path}, &out, &err), kReaderOk);
  EXPECT_EQ(out, absl::StrCat(kEntry, "\n"));
  EXPECT_TRUE(absl::StrContains(err, "1 decrypted, 0 plain, 4 damaged")) << err;
}

// One run for many files: each key is read once, and --with-source tells
// which file and line every printed line comes from.
TEST_F(TypingLogReaderTest, OneRunForManyFiles) {
  const std::string a = WriteFile(
      "typing-2026-11.jsonl",
      absl::StrCat(Encrypt(kEntry, key_, 1), "\n\n", kPlain, "\n"));
  const std::string b = WriteFile(
      "typing-2026-12.jsonl", absl::StrCat(Encrypt("{\"revert\":1}", key_, 1),
                                          "\n"));
  std::string out, err;
  EXPECT_EQ(Run({"--with-source", a, b}, &out, &err), kReaderOk);
  EXPECT_EQ(out, absl::StrCat("0\t1\t", kEntry, "\n0\t3\t", kPlain,
                              "\n1\t1\t{\"revert\":1}\n"));
  absl::MutexLock lock(keys_->mutex);
  EXPECT_EQ(keys_->reads, 1);
}

TEST_F(TypingLogReaderTest, ToolPrintsPlainLinesOnly) {
  const std::string a = WriteFile("typing-2026-11.jsonl",
                                  absl::StrCat(Encrypt(kEntry, key_), "\n"));
  const std::string b = WriteFile("typing-2026-12.jsonl",
                                  absl::StrCat(kPlain, "\n"));
  std::string out, err;
  EXPECT_EQ(Run({"--keychain", "/some/test.keychain-db", a, b}, &out, &err),
            kReaderOk);
  EXPECT_EQ(keychain_arg_, "/some/test.keychain-db");
  EXPECT_EQ(out, absl::StrCat(kEntry, "\n", kPlain, "\n"));
  EXPECT_TRUE(absl::StrContains(err, "1 decrypted, 1 plain, 0 damaged")) << err;
  EXPECT_FALSE(absl::StrContains(err, "秘密")) << err;
}

TEST_F(TypingLogReaderTest, ToolReportsMissingKeys) {
  keys_->Remove(id_);
  const std::string a = WriteFile("typing-2026-12.jsonl",
                                  absl::StrCat(Encrypt(kEntry, key_), "\n",
                                               kPlain, "\n"));
  std::string out, err;
  EXPECT_EQ(Run({a}, &out, &err), kReaderMissingKey);
  EXPECT_EQ(keychain_arg_, "");
  EXPECT_EQ(out, absl::StrCat(kPlain, "\n"));
  EXPECT_TRUE(absl::StrContains(err, id_)) << err;

  // Denied (the user said no) is the same.
  keys_->AddKey(key_);
  {
    absl::MutexLock lock(keys_->mutex);
    keys_->denied.insert(id_);
  }
  EXPECT_EQ(Run({a}, &out, &err), kReaderMissingKey);
}

TEST_F(TypingLogReaderTest, ToolErrors) {
  std::string out, err;
  EXPECT_EQ(Run({}, &out, &err), kReaderUsage);
  EXPECT_EQ(Run({"--unknown"}, &out, &err), kReaderUsage);
  EXPECT_EQ(Run({FileUtil::JoinPath(SystemUtil::GetUserProfileDirectory(), "missing")},
                &out, &err),
            kReaderError);
  EXPECT_EQ(out, "");
}

}  // namespace
}  // namespace typing_log
}  // namespace mozc
