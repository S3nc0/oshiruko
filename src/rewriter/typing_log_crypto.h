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

// Encryption of typing log lines.
//
// Every line of the typing log is stored as one record line:
//
//   {"enc":1,"key":"<key id>","seq":<n>,"data":"<base64>"}
//
// "enc" is the format version, "key" names the key (16 hex digits, see KeyId),
// "seq" numbers the records of one key in one file (1, 2, 3, ...) and "data"
// is base64 of IV (16 bytes) || ciphertext || tag (32 bytes).
//
// Construction (version 1): AES-256-CBC with PKCS#7 padding and a random IV,
// then HMAC-SHA256 over the header and the ciphertext (encrypt-then-MAC). The
// encryption key and the MAC key are separate keys derived from the 256-bit
// log key with HMAC-SHA256 and fixed labels. CommonCrypto has no public
// authenticated mode (GCM is private API), so this is the standard way to get
// authenticated encryption from the system's public crypto. The tag covers the
// version, the key id, the sequence number, the IV and the ciphertext, and is
// checked before anything is decrypted, so a changed, cut or swapped record is
// refused as a whole.
//
// Each record is checked alone. Whole lines that were removed, repeated or
// moved are found only through "seq": the reader warns when the numbers of a
// file do not run 1, 2, 3, ... and leaves out a number it has already seen.
// Lines removed from the end of a file cannot be noticed.
//
// Only Apple platforms have the system crypto; elsewhere every call fails, and
// the logger then writes nothing.

#ifndef MOZC_REWRITER_TYPING_LOG_CRYPTO_H_
#define MOZC_REWRITER_TYPING_LOG_CRYPTO_H_

#include <cstddef>
#include <cstdint>
#include <string>

#include "absl/strings/string_view.h"

namespace mozc {
namespace typing_log {

inline constexpr size_t kKeySize = 32;    // 256-bit log key.
inline constexpr size_t kIvSize = 16;     // AES block.
inline constexpr size_t kTagSize = 32;    // HMAC-SHA256.
inline constexpr size_t kKeyIdSize = 16;  // Hex digits.
inline constexpr int kFormatVersion = 1;

// True if the system crypto is there (Apple platforms).
bool IsAvailable();

// The key's name: the first 8 bytes of HMAC-SHA256(key, label) in lower-case
// hex. It tells keys apart without saying anything about them. Returns "" for
// a key of the wrong size.
std::string KeyId(absl::string_view key);

// Fills `out` with `size` random bytes from the system. False on failure.
bool RandomBytes(size_t size, std::string* out);

// Overwrites the bytes with zeros in a way the compiler keeps, then empties
// the string. For keys and plain text that are no longer needed. Copies made
// earlier (a string that grew, a buffer of the system) are not reached.
void Wipe(std::string* s);
void WipeBytes(void* data, size_t size);

// Encrypts one line (without its line break) into one record line (without a
// line break) with sequence number `seq` (>= 1). False if the key has the
// wrong size, `seq` is 0 or the system call failed.
bool EncryptLine(absl::string_view key, absl::string_view plain, uint64_t seq,
                 std::string* record);
// Same with a given IV. For tests only.
bool EncryptLineWithIv(absl::string_view key, absl::string_view plain,
                       uint64_t seq, absl::string_view iv,
                       std::string* record);

// The parts of a record line, checked only for their form.
struct Record {
  int version = 0;
  std::string key_id;
  uint64_t seq = 0;
  std::string data;  // Decoded: IV || ciphertext || tag.
};

// True if `line` has the exact form of a record line (any key id; the tag is
// not checked). Anything else is treated as plain text.
bool ParseRecord(absl::string_view line, Record* record);

// True if `line` has the form of a record line, also with a "seq" the writer
// never makes (0, a leading zero, more than 20 digits, above 2^64-1). Such a
// line is not a valid record (ParseRecord is false) but is no plain text
// either: readers count it as damaged and conversion keeps it as it is.
bool LooksLikeRecord(absl::string_view line);

enum class DecryptResult {
  kOk,
  kNotARecord,  // Not a record line (plain text, or damaged beyond its form).
  kWrongKey,    // A record made with another key.
  kDamaged,     // A record of this key whose tag or padding does not match.
};

DecryptResult DecryptLine(absl::string_view key, absl::string_view line,
                          std::string* plain);
// Same for a record already parsed.
DecryptResult DecryptRecord(absl::string_view key, const Record& record,
                            std::string* plain);

}  // namespace typing_log
}  // namespace mozc

#endif  // MOZC_REWRITER_TYPING_LOG_CRYPTO_H_
