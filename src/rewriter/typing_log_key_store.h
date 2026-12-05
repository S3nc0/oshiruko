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

// Where the typing log keys are kept: the login Keychain on macOS
// (typing_log_keychain.h), a fake in tests.

#ifndef MOZC_REWRITER_TYPING_LOG_KEY_STORE_H_
#define MOZC_REWRITER_TYPING_LOG_KEY_STORE_H_

#include <string>
#include <vector>

#include "absl/strings/string_view.h"

namespace mozc {
namespace typing_log {

// One key per item, named by its key id. Each call returns at once and, in the
// converter, never shows any window.
class KeyStore {
 public:
  enum class Result {
    kOk,
    kNotFound,  // No such item.
    kDenied,    // The item exists, but this program may not read it without
                // asking the user.
    kLocked,    // The keychain is locked. (The Keychain store reports a locked
                // keychain as kDenied; callers check IsUnlocked() first.)
    kError,     // Anything else.
  };

  virtual ~KeyStore() = default;

  // False if the keychain is locked or cannot be checked.
  virtual bool IsUnlocked() = 0;
  // Ids of every stored key, newest first. Reads names only, no keys.
  virtual Result ListKeyIds(std::vector<std::string>* ids) = 0;
  // Whether the item still exists. Reads its name only.
  virtual Result Contains(absl::string_view key_id) = 0;
  virtual Result Read(absl::string_view key_id, std::string* key) = 0;
  // Adds a new item; never replaces one.
  virtual Result Add(absl::string_view key_id, absl::string_view key) = 0;
  // A new random 256-bit key.
  virtual bool NewKey(std::string* key) = 0;
};

}  // namespace typing_log
}  // namespace mozc

#endif  // MOZC_REWRITER_TYPING_LOG_KEY_STORE_H_
