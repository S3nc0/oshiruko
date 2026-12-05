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

// For memset_s (C11 Annex K), before any header can include <string.h>.
#define __STDC_WANT_LIB_EXT1__ 1

#include "rewriter/typing_log_crypto.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>

#include "absl/strings/ascii.h"
#include "absl/strings/escaping.h"
#include "absl/strings/match.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/string_view.h"
#include "absl/strings/strip.h"

#include <string.h>

#ifdef __APPLE__
#include <CommonCrypto/CommonCryptor.h>
#include <CommonCrypto/CommonHMAC.h>
#include <CommonCrypto/CommonRandom.h>
#endif  // __APPLE__

namespace mozc {
namespace typing_log {
namespace {

constexpr absl::string_view kEncLabel = "Oshiruko typing log 1 encryption";
constexpr absl::string_view kMacLabel = "Oshiruko typing log 1 authentication";
constexpr absl::string_view kKeyIdLabel = "Oshiruko typing log key id";
// Goes in front of what the tag covers, with the version and the key id, so a
// record cannot be passed off as one of another version or key.
constexpr absl::string_view kTagContext = "Oshiruko typing log record";

constexpr absl::string_view kPrefix = "{\"enc\":";
constexpr absl::string_view kKeyPart = ",\"key\":\"";
constexpr absl::string_view kSeqPart = "\",\"seq\":";
constexpr absl::string_view kDataPart = ",\"data\":\"";
constexpr absl::string_view kSuffix = "\"}";

// Smallest record: IV, one block, tag.
constexpr size_t kMinData = kIvSize + 16 + kTagSize;

#ifdef __APPLE__
std::string Hmac(absl::string_view key, absl::string_view data) {
  std::string out(CC_SHA256_DIGEST_LENGTH, '\0');
  CCHmac(kCCHmacAlgSHA256, key.data(), key.size(), data.data(), data.size(),
         out.data());
  return out;
}
#endif  // __APPLE__

// Same running time for equal and different strings of one length.
bool EqualInConstantTime(absl::string_view a, absl::string_view b) {
  if (a.size() != b.size()) {
    return false;
  }
  uint8_t diff = 0;
  for (size_t i = 0; i < a.size(); ++i) {
    diff |= static_cast<uint8_t>(a[i]) ^ static_cast<uint8_t>(b[i]);
  }
  return diff == 0;
}

std::string TagInput(int version, absl::string_view key_id, uint64_t seq,
                     absl::string_view iv_and_ciphertext) {
  const std::string nul(1, '\0');
  return absl::StrCat(kTagContext, nul, version, nul, key_id, nul, seq, nul,
                      iv_and_ciphertext);
}

// Wipes a derived key when it goes out of scope.
class ScopedWipe {
 public:
  explicit ScopedWipe(std::string* s) : s_(s) {}
  ScopedWipe(const ScopedWipe&) = delete;
  ScopedWipe& operator=(const ScopedWipe&) = delete;
  ~ScopedWipe() { Wipe(s_); }

 private:
  std::string* const s_;
};

bool IsLowerHex(absl::string_view s) {
  for (const char c : s) {
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
      return false;
    }
  }
  return true;
}

bool IsBase64Text(absl::string_view s) {
  if (s.empty() || s.size() % 4 != 0) {
    return false;
  }
  size_t pad = 0;
  for (const char c : s) {
    if (c == '=') {
      ++pad;
      continue;
    }
    if (pad != 0) {
      return false;  // '=' only at the end.
    }
    if (!absl::ascii_isalnum(c) && c != '+' && c != '/') {
      return false;
    }
  }
  return pad <= 2;
}

}  // namespace

void WipeBytes(void* data, size_t size) {
  if (data == nullptr || size == 0) {
    return;
  }
#ifdef __APPLE__
  memset_s(data, size, 0, size);
#else   // __APPLE__
  volatile unsigned char* p = static_cast<volatile unsigned char*>(data);
  for (size_t i = 0; i < size; ++i) {
    p[i] = 0;
  }
#endif  // __APPLE__
}

void Wipe(std::string* s) {
  if (s == nullptr) {
    return;
  }
  // The whole buffer, also what is left of a longer earlier value.
  s->resize(s->capacity());
  WipeBytes(s->data(), s->size());
  s->clear();
}

bool IsAvailable() {
#ifdef __APPLE__
  return true;
#else   // __APPLE__
  return false;
#endif  // __APPLE__
}

std::string KeyId(absl::string_view key) {
#ifdef __APPLE__
  if (key.size() != kKeySize) {
    return "";
  }
  return absl::BytesToHexString(Hmac(key, kKeyIdLabel).substr(0, 8));
#else   // __APPLE__
  return "";
#endif  // __APPLE__
}

bool RandomBytes(size_t size, std::string* out) {
#ifdef __APPLE__
  out->assign(size, '\0');
  if (CCRandomGenerateBytes(out->data(), size) != kCCSuccess) {
    out->clear();
    return false;
  }
  return true;
#else   // __APPLE__
  return false;
#endif  // __APPLE__
}

bool EncryptLine(absl::string_view key, absl::string_view plain, uint64_t seq,
                 std::string* record) {
  std::string iv;
  if (!RandomBytes(kIvSize, &iv)) {
    return false;
  }
  return EncryptLineWithIv(key, plain, seq, iv, record);
}

bool EncryptLineWithIv(absl::string_view key, absl::string_view plain,
                       uint64_t seq, absl::string_view iv,
                       std::string* record) {
#ifdef __APPLE__
  if (key.size() != kKeySize || iv.size() != kIvSize || seq == 0) {
    return false;
  }
  std::string enc_key = Hmac(key, kEncLabel);
  std::string mac_key = Hmac(key, kMacLabel);
  const ScopedWipe wipe_enc(&enc_key);
  const ScopedWipe wipe_mac(&mac_key);
  std::string data(iv);
  data.resize(kIvSize + plain.size() + kCCBlockSizeAES128);
  size_t moved = 0;
  if (CCCrypt(kCCEncrypt, kCCAlgorithmAES, kCCOptionPKCS7Padding,
              enc_key.data(), enc_key.size(), iv.data(), plain.data(),
              plain.size(), data.data() + kIvSize, data.size() - kIvSize,
              &moved) != kCCSuccess) {
    return false;
  }
  data.resize(kIvSize + moved);
  const std::string key_id = KeyId(key);
  absl::StrAppend(&data,
                  Hmac(mac_key, TagInput(kFormatVersion, key_id, seq, data)));
  *record = absl::StrCat(kPrefix, kFormatVersion, kKeyPart, key_id, kSeqPart,
                         seq, kDataPart, absl::Base64Escape(data), kSuffix);
  return true;
#else   // __APPLE__
  return false;
#endif  // __APPLE__
}

namespace {

// The form of a record line. *seq_in_range tells whether "seq" is a number
// the writer can make (1 to 2^64-1, no leading zero); the form itself allows
// any digits there.
bool ParseForm(absl::string_view line, Record* record, bool* seq_in_range) {
  *seq_in_range = false;
  if (!absl::ConsumePrefix(&line, kPrefix) ||
      !absl::ConsumeSuffix(&line, kSuffix)) {
    return false;
  }
  const size_t key_pos = line.find(kKeyPart);
  if (key_pos == absl::string_view::npos || key_pos == 0 || key_pos > 4) {
    return false;
  }
  int version = 0;
  const absl::string_view version_text = line.substr(0, key_pos);
  for (const char c : version_text) {
    if (c < '0' || c > '9') {
      return false;
    }
  }
  if (!absl::SimpleAtoi(version_text, &version) || version <= 0) {
    return false;
  }
  line.remove_prefix(key_pos + kKeyPart.size());
  if (line.size() < kKeyIdSize + kDataPart.size()) {
    return false;
  }
  const absl::string_view key_id = line.substr(0, kKeyIdSize);
  line.remove_prefix(kKeyIdSize);
  if (!IsLowerHex(key_id) || !absl::ConsumePrefix(&line, kSeqPart)) {
    return false;
  }
  // Digits. In range: decimal, no leading zero, 1 to 2^64-1 (at most 20
  // digits).
  const size_t seq_end = line.find(',');
  if (seq_end == absl::string_view::npos || seq_end == 0) {
    return false;
  }
  const absl::string_view seq_text = line.substr(0, seq_end);
  for (const char c : seq_text) {
    if (c < '0' || c > '9') {
      return false;
    }
  }
  uint64_t seq = 0;
  const bool in_range = seq_text.size() <= 20 && seq_text[0] != '0' &&
                        absl::SimpleAtoi(seq_text, &seq) && seq != 0;
  line.remove_prefix(seq_end);
  if (!absl::ConsumePrefix(&line, kDataPart) || !IsBase64Text(line)) {
    return false;
  }
  std::string data;
  if (!absl::Base64Unescape(line, &data)) {
    return false;
  }
  record->version = version;
  record->key_id = std::string(key_id);
  record->seq = seq;
  record->data = std::move(data);
  *seq_in_range = in_range;
  return true;
}

}  // namespace

bool ParseRecord(absl::string_view line, Record* record) {
  bool seq_in_range = false;
  Record parsed;
  if (!ParseForm(line, &parsed, &seq_in_range) || !seq_in_range) {
    return false;
  }
  *record = std::move(parsed);
  return true;
}

bool LooksLikeRecord(absl::string_view line) {
  Record parsed;
  bool seq_in_range = false;
  return ParseForm(line, &parsed, &seq_in_range);
}

DecryptResult DecryptLine(absl::string_view key, absl::string_view line,
                          std::string* plain) {
  Record record;
  if (!ParseRecord(line, &record)) {
    return DecryptResult::kNotARecord;
  }
  return DecryptRecord(key, record, plain);
}

DecryptResult DecryptRecord(absl::string_view key, const Record& record,
                            std::string* plain) {
#ifdef __APPLE__
  const std::string key_id = KeyId(key);
  if (key_id.empty() || record.key_id != key_id) {
    return DecryptResult::kWrongKey;
  }
  const absl::string_view data = record.data;
  if (record.version != kFormatVersion || data.size() < kMinData ||
      (data.size() - kIvSize - kTagSize) % kCCBlockSizeAES128 != 0) {
    return DecryptResult::kDamaged;
  }
  const absl::string_view body = data.substr(0, data.size() - kTagSize);
  const absl::string_view tag = data.substr(data.size() - kTagSize);
  std::string mac_key = Hmac(key, kMacLabel);
  const ScopedWipe wipe_mac(&mac_key);
  if (!EqualInConstantTime(
          Hmac(mac_key,
               TagInput(record.version, record.key_id, record.seq, body)),
          tag)) {
    return DecryptResult::kDamaged;
  }
  std::string enc_key = Hmac(key, kEncLabel);
  const ScopedWipe wipe_enc(&enc_key);
  const absl::string_view iv = body.substr(0, kIvSize);
  const absl::string_view ciphertext = body.substr(kIvSize);
  std::string out(ciphertext.size(), '\0');
  size_t moved = 0;
  if (CCCrypt(kCCDecrypt, kCCAlgorithmAES, kCCOptionPKCS7Padding,
              enc_key.data(), enc_key.size(), iv.data(), ciphertext.data(),
              ciphertext.size(), out.data(), out.size(),
              &moved) != kCCSuccess) {
    Wipe(&out);
    return DecryptResult::kDamaged;
  }
  // Padding bytes beyond `moved` are plain text too.
  WipeBytes(out.data() + moved, out.size() - moved);
  out.resize(moved);
  *plain = std::move(out);
  return DecryptResult::kOk;
#else   // __APPLE__
  return DecryptResult::kWrongKey;
#endif  // __APPLE__
}

}  // namespace typing_log
}  // namespace mozc
