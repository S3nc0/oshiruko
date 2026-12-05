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

#include "rewriter/typing_log_crypto.h"

#include <string>

#include "absl/strings/escaping.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/match.h"
#include "absl/strings/string_view.h"
#include "testing/gunit.h"

namespace mozc {
namespace typing_log {
namespace {

// Made-up text. tools/ai/tests/test_typing_log_encrypted.py checks the same
// records with a second implementation of the format (Python's hmac and
// CommonCrypto through ctypes). Change both together.
constexpr absl::string_view kLogLine =
    "{\"t\":\"2026-12-03T08:40:01+00:00\",\"id\":101,"
    "\"context\":\"グリーンリーフ\","
    "\"reading\":\"せんじつはきしゃの\",\"output\":\"先日は貴社の\","
    "\"segs\":[[\"せんじつは\",\"先日は\"],[\"きしゃの\",\"貴社の\"]]}";
constexpr absl::string_view kRevertLine = "{\"revert\":101}";
constexpr absl::string_view kTestKeyId = "cfb9f3bd560e56d1";
constexpr absl::string_view kLogRecord =
    "{\"enc\":1,\"key\":\"cfb9f3bd560e56d1\",\"seq\":1,\"data\":\""
    "oKGio6SlpqeoqaqrrK2ur2WKO90NtM63PT+drWY4nFQ+ZGe9s75D5yHIIwr56NdnRoVmBrHrDh2Lx"
    "jn3Dz1k406HdPvw6w8encKT8bisIR9Hjyw2CPZ6DXMoB12Ye6gS/zxoPSgQX7WMlbpD/p6taYHgYb"
    "7xHPn4VuWzOym5+sYmd4OgbSUh11KMg6nMeAmD/ZPSTl1FzymsL2v+5vc1IO370AghZOtcQC5J+ou"
    "T6Dlm3p23Qs+28aZQ9xnOAP+Xp5nVC0B5+QJaBu67ule9msI43ahCSsrJiiB7AZzzt/K1X5t3eXnvG"
    "1eiNdYKYiuHjv0eum2himZ7DD7DStL7EqbCoWpMyhatGfuHMx3YSkk=\"}";
constexpr absl::string_view kRevertRecord =
    "{\"enc\":1,\"key\":\"cfb9f3bd560e56d1\",\"seq\":2,\"data\":\""
    "oKGio6SlpqeoqaqrrK2ur3ke+v/89vTl5wSdmNN6GmCr5iKZfeVorSKIdxBKRhOiTw62vi0ot7rs"
    "THefVMHLuQ==\"}";

std::string TestKey() {
  std::string key;
  for (int i = 0; i < 32; ++i) {
    key += static_cast<char>(i);
  }
  return key;
}

std::string TestIv() {
  std::string iv;
  for (int i = 0xa0; i < 0xb0; ++i) {
    iv += static_cast<char>(i);
  }
  return iv;
}

std::string OtherKey() { return std::string(32, 'k'); }

TEST(TypingLogCryptoTest, KnownRecords) {
  ASSERT_TRUE(IsAvailable());
  EXPECT_EQ(KeyId(TestKey()), kTestKeyId);
  std::string record;
  ASSERT_TRUE(EncryptLineWithIv(TestKey(), kLogLine, 1, TestIv(), &record));
  EXPECT_EQ(record, kLogRecord);
  ASSERT_TRUE(EncryptLineWithIv(TestKey(), kRevertLine, 2, TestIv(), &record));
  EXPECT_EQ(record, kRevertRecord);

  std::string plain;
  EXPECT_EQ(DecryptLine(TestKey(), kLogRecord, &plain), DecryptResult::kOk);
  EXPECT_EQ(plain, kLogLine);
  EXPECT_EQ(DecryptLine(TestKey(), kRevertRecord, &plain), DecryptResult::kOk);
  EXPECT_EQ(plain, kRevertLine);
}

TEST(TypingLogCryptoTest, RoundTripAndRandomIv) {
  std::string a, b, plain;
  ASSERT_TRUE(EncryptLine(TestKey(), kLogLine, 1, &a));
  ASSERT_TRUE(EncryptLine(TestKey(), kLogLine, 1, &b));
  EXPECT_NE(a, b);  // A new IV each time.
  for (const std::string& record : {a, b}) {
    EXPECT_FALSE(absl::StrContains(record, "貴社"));
    EXPECT_EQ(record.find('\n'), std::string::npos);
    EXPECT_EQ(DecryptLine(TestKey(), record, &plain), DecryptResult::kOk);
    EXPECT_EQ(plain, kLogLine);
  }
  // Empty and block-sized lines too.
  for (const absl::string_view text : {"", "0123456789abcdef", "あ"}) {
    ASSERT_TRUE(EncryptLine(TestKey(), text, 7, &a));
    EXPECT_EQ(DecryptLine(TestKey(), a, &plain), DecryptResult::kOk);
    EXPECT_EQ(plain, text);
  }
}

TEST(TypingLogCryptoTest, KeysMustHaveTheRightSize) {
  std::string record;
  EXPECT_EQ(KeyId("short"), "");
  EXPECT_FALSE(EncryptLine("short", kLogLine, 1, &record));
  EXPECT_FALSE(EncryptLine(std::string(33, 'k'), kLogLine, 1, &record));
  EXPECT_FALSE(EncryptLineWithIv(TestKey(), kLogLine, 1, "short iv", &record));
  // Sequence numbers start at 1.
  EXPECT_FALSE(EncryptLine(TestKey(), kLogLine, 0, &record));
  EXPECT_NE(KeyId(TestKey()), KeyId(OtherKey()));
}

TEST(TypingLogCryptoTest, RecordForm) {
  Record record;
  ASSERT_TRUE(ParseRecord(kLogRecord, &record));
  EXPECT_EQ(record.version, 1);
  EXPECT_EQ(record.key_id, kTestKeyId);
  EXPECT_EQ(record.seq, 1);
  EXPECT_EQ(record.data.substr(0, 16), TestIv());
  ASSERT_TRUE(EncryptLine(TestKey(), kLogLine, 18446744073709551615u,
                          &record.data));
  Record big;
  ASSERT_TRUE(ParseRecord(record.data, &big));
  EXPECT_EQ(big.seq, 18446744073709551615u);

  // Plain lines and anything not exactly of the form.
  for (const absl::string_view line : {
           kLogLine,
           kRevertLine,
           absl::string_view(""),
           absl::string_view("{\"enc\":1}"),
           absl::string_view(" {\"enc\":1,\"key\":\"cfb9f3bd560e56d1\","
                             "\"seq\":1,\"data\":\"AAAA\"}"),
           absl::string_view("{\"enc\":1,\"key\":\"CFB9F3BD560E56D1\","
                             "\"seq\":1,\"data\":\"AAAA\"}"),
           absl::string_view("{\"enc\":1,\"key\":\"cfb9f3bd560e56d\","
                             "\"seq\":1,\"data\":\"AAAA\"}"),
           absl::string_view("{\"enc\":x,\"key\":\"cfb9f3bd560e56d1\","
                             "\"seq\":1,\"data\":\"AAAA\"}"),
           absl::string_view("{\"enc\":1,\"key\":\"cfb9f3bd560e56d1\","
                             "\"seq\":1,\"data\":\"AA=A\"}"),
           absl::string_view("{\"enc\":1,\"key\":\"cfb9f3bd560e56d1\","
                             "\"seq\":1,\"data\":\"AAA\"}"),
           absl::string_view("{\"enc\":1,\"key\":\"cfb9f3bd560e56d1\","
                             "\"seq\":1,\"data\":\"AAAA\"} "),
           // No, zero, signed, leading-zero or too long sequence numbers.
           absl::string_view("{\"enc\":1,\"key\":\"cfb9f3bd560e56d1\","
                             "\"data\":\"AAAA\"}"),
           absl::string_view("{\"enc\":1,\"key\":\"cfb9f3bd560e56d1\","
                             "\"seq\":0,\"data\":\"AAAA\"}"),
           absl::string_view("{\"enc\":1,\"key\":\"cfb9f3bd560e56d1\","
                             "\"seq\":-1,\"data\":\"AAAA\"}"),
           absl::string_view("{\"enc\":1,\"key\":\"cfb9f3bd560e56d1\","
                             "\"seq\":01,\"data\":\"AAAA\"}"),
           absl::string_view("{\"enc\":1,\"key\":\"cfb9f3bd560e56d1\","
                             "\"seq\":184467440737095516160,\"data\":"
                             "\"AAAA\"}"),
           absl::string_view("{\"enc\":1,\"key\":\"cfb9f3bd560e56d1\","
                             "\"seq\":,\"data\":\"AAAA\"}"),
       }) {
    EXPECT_FALSE(ParseRecord(line, &record)) << line;
    std::string plain;
    EXPECT_EQ(DecryptLine(TestKey(), line, &plain), DecryptResult::kNotARecord)
        << line;
  }
}

TEST(TypingLogCryptoTest, Wipe) {
  char bytes[] = "secret";
  WipeBytes(bytes, sizeof(bytes));
  for (const char c : bytes) {
    EXPECT_EQ(c, '\0');
  }
  std::string text = "a typed line that is no longer needed";
  Wipe(&text);
  EXPECT_TRUE(text.empty());
  Wipe(&text);  // Empty is fine.
}

// A record whose number the writer never makes is no valid record, but it is
// no plain text either.
TEST(TypingLogCryptoTest, OutOfRangeNumbersLookLikeRecords) {
  EXPECT_TRUE(LooksLikeRecord(kLogRecord));
  for (const absl::string_view seq :
       {"0", "01", "000000000000000000001", "18446744073709551616",
        "99999999999999999999999999"}) {
    const std::string line = absl::StrCat(
        "{\"enc\":1,\"key\":\"cfb9f3bd560e56d1\",\"seq\":", seq,
        ",\"data\":\"AAAA\"}");
    Record record;
    EXPECT_FALSE(ParseRecord(line, &record)) << line;
    EXPECT_TRUE(LooksLikeRecord(line)) << line;
  }
  for (const absl::string_view line :
       {kLogLine, kRevertLine, absl::string_view(""),
        absl::string_view("{\"enc\":1,\"key\":\"cfb9f3bd560e56d1\","
                          "\"seq\":-1,\"data\":\"AAAA\"}"),
        absl::string_view("{\"enc\":1,\"key\":\"cfb9f3bd560e56d1\","
                          "\"seq\":,\"data\":\"AAAA\"}"),
        absl::string_view("{\"enc\":1,\"key\":\"cfb9f3bd560e56d1\","
                          "\"data\":\"AAAA\"}")}) {
    EXPECT_FALSE(LooksLikeRecord(line)) << line;
  }
}

TEST(TypingLogCryptoTest, WrongKey) {
  std::string plain = "unchanged";
  EXPECT_EQ(DecryptLine(OtherKey(), kLogRecord, &plain),
            DecryptResult::kWrongKey);
  EXPECT_EQ(plain, "unchanged");
}

// Every changed byte, a cut, a swapped tag or IV, a record moved to another
// key id or version: refused as a whole, nothing decrypted.
TEST(TypingLogCryptoTest, DetectsTamperingAndTruncation) {
  Record record;
  ASSERT_TRUE(ParseRecord(kLogRecord, &record));
  auto with_data = [](absl::string_view data, absl::string_view key_id = kTestKeyId,
                      int version = 1, uint64_t seq = 1) {
    return absl::StrCat("{\"enc\":", version, ",\"key\":\"", key_id,
                        "\",\"seq\":", seq, ",\"data\":\"",
                        absl::Base64Escape(data), "\"}");
  };
  std::string plain;
  // Control: rebuilding the record gives it back.
  ASSERT_EQ(with_data(record.data), kLogRecord);

  for (size_t i = 0; i < record.data.size(); ++i) {
    std::string data = record.data;
    data[i] ^= 0x01;
    EXPECT_EQ(DecryptLine(TestKey(), with_data(data), &plain),
              DecryptResult::kDamaged)
        << "byte " << i;
  }
  for (size_t cut = 1; cut < record.data.size(); cut += 7) {
    EXPECT_EQ(DecryptLine(TestKey(),
                          with_data(record.data.substr(
                              0, record.data.size() - cut)),
                          &plain),
              DecryptResult::kDamaged)
        << "cut " << cut;
  }
  // The tag of another record.
  Record other;
  ASSERT_TRUE(ParseRecord(kRevertRecord, &other));
  std::string swapped = record.data;
  swapped.replace(swapped.size() - 32, 32, other.data.substr(other.data.size() - 32));
  EXPECT_EQ(DecryptLine(TestKey(), with_data(swapped), &plain),
            DecryptResult::kDamaged);
  // Same data under another sequence number: a line moved or repeated
  // cannot be renumbered.
  EXPECT_EQ(DecryptLine(TestKey(), with_data(record.data, kTestKeyId, 1, 2),
                        &plain),
            DecryptResult::kDamaged);
  // Same data under another version number.
  EXPECT_EQ(DecryptLine(TestKey(), with_data(record.data, kTestKeyId, 2), &plain),
            DecryptResult::kDamaged);
  // A record of the test key relabelled with the other key's id, read with
  // the other key: the tag covers the key id and the key.
  EXPECT_EQ(DecryptLine(OtherKey(),
                        with_data(record.data, KeyId(OtherKey())), &plain),
            DecryptResult::kDamaged);
  // A line cut in the middle is no record at all.
  EXPECT_EQ(DecryptLine(TestKey(), kLogRecord.substr(0, 60), &plain),
            DecryptResult::kNotARecord);
}

}  // namespace
}  // namespace typing_log
}  // namespace mozc
